// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "packet_runtime_internal.h"
#include "packet_runtime.h"

#include <core/task/gpu/scheduler.h>
#include <core/task/gpu/graph/task_graph.h>
#include <core/common/log.h>
#include <core/graphics/timing/gpu_timing.h>

#include <global/exception.h>
#include <global/simd/vector.h>
#include <global/simd/vector_arithmetic.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class GpuGraphSubmissionTransaction::AcceptedPacketPublicationGuard final : NoCopy{
public:
    AcceptedPacketPublicationGuard(
        GpuGraphSubmissionTransaction& transaction,
        GpuTaskGraph& graph,
        GpuPacketSubmissionLease& lease,
        const GpuCompiledGraph& compiledGraph,
        const GpuCompiledGraph::ReadView& planAccess,
        const GpuSubmissionPacketId packet,
        const QueueSubmissionToken& token,
        const NativeSubmissionInfo& nativeSubmissionInfo,
        const NotNull<GpuTimingSubmissionTicket*>* const timingTickets,
        const usize timingTicketCount
    )noexcept
        : m_transaction(transaction)
        , m_graph(graph)
        , m_compiledGraph(compiledGraph)
        , m_planAccess(planAccess)
        , m_lease(lease)
        , m_token(token)
        , m_nativeSubmissionInfo(nativeSubmissionInfo)
        , m_timingTickets(timingTickets)
        , m_packet(packet)
        , m_timingTicketCount(timingTicketCount)
    {}
    ~AcceptedPacketPublicationGuard()noexcept{
        if(!m_active)
            return;
        m_transaction.abandonTimingTicketsWithoutCallbacks(m_timingTickets, m_timingTicketCount);
        publish();
    }


public:
    void complete()noexcept{
        if(!m_active)
            FOUNDATION_FATAL_ASSERT_MSG(false, "accepted packet publication guard may complete exactly once");
        publish();
    }


private:
    void publish()noexcept{
        m_graph.completePacketSubmissionAcceptance(m_compiledGraph, m_planAccess, m_packet, m_lease);
        m_transaction.commitAcceptedPacket(m_graph, m_compiledGraph, m_packet, m_token, m_nativeSubmissionInfo);
        m_active = false;
    }


private:
    GpuGraphSubmissionTransaction& m_transaction;
    GpuTaskGraph& m_graph;
    const GpuCompiledGraph& m_compiledGraph;
    const GpuCompiledGraph::ReadView& m_planAccess;
    GpuPacketSubmissionLease& m_lease;
    const QueueSubmissionToken m_token;
    const NativeSubmissionInfo m_nativeSubmissionInfo;
    const NotNull<GpuTimingSubmissionTicket*>* const m_timingTickets = nullptr;
    const GpuSubmissionPacketId m_packet;
    const usize m_timingTicketCount = 0u;
    b8 m_active = true;
};


GpuGraphSubmissionTransaction::~GpuGraphSubmissionTransaction()noexcept{
    SubmissionOperation submissionOperation(*this, SubmissionOperationMode::WaitExclusiveBarrier);
    if(!submissionOperation.valid())
        FOUNDATION_FATAL_ASSERT_MSG(false, "GpuGraphSubmissionTransaction destruction requires active operations to finish first");

    NothrowScopedLock lock(m_mutex);
    if(m_activeSubmissionBinding.valid() && (!m_submissionBindingResolved || !allPacketsTerminalLocked()))
        FOUNDATION_FATAL_ASSERT_MSG(false, "GpuGraphSubmissionTransaction destruction requires its active graph attempt to resolve first");
}


void GpuGraphSubmissionTransaction::reset(const GpuCompiledGraph& compiledGraph){
    if(tryReset(compiledGraph))
        return;

    FOUNDATION_FATAL_ASSERT_MSG(false, "GpuGraphSubmissionTransaction::reset requires every owned packet to resolve first");
}


b8 GpuGraphSubmissionTransaction::tryReset(const GpuCompiledGraph& compiledGraph){
    SubmissionOperation submissionOperation(*this, SubmissionOperationMode::TryExclusiveBarrier);
    if(!submissionOperation.valid())
        return false;
    GpuCompiledGraph::ReadView planAccess(compiledGraph);
    if(!planAccess.valid())
        return false;

    {
        NothrowScopedLock lock(m_mutex);
        if(m_activeSubmissionBinding.valid() && (!m_submissionBindingResolved || !allPacketsTerminalLocked()))
            return false;
    }

    const GpuPhysicalQueueTopology queueTopology = planAccess.queueTopology();
    GraphicsVector<PacketRuntime>& nextPackets = m_resetStagingPackets;
    GraphicsVector<LatestAcceptedQueueToken>& nextLatestAcceptedQueueTokens = m_resetStagingLatestAcceptedQueueTokens;
    nextPackets.clear();
    nextLatestAcceptedQueueTokens.clear();
    nextPackets.resize(planAccess.packetCount());
    nextLatestAcceptedQueueTokens.reserve(queueTopology.queueCount);

    const u64 nextGeneration = planAccess.generation();
    const u64 nextPlanGeneration = planAccess.planGeneration();
    const u64 nextResetGeneration = GpuTaskGraph::AllocateGeneration();
    const u16 nextDeviceGeneration = planAccess.deviceGeneration();
    const u64 nextAcceptanceRevision = GpuPacketRuntimeDetail::AllocateAcceptanceRevision();
    GpuTaskGraphSubmissionStatistics nextSubmissionStatistics;
    nextSubmissionStatistics.graphGeneration = nextGeneration;
    nextSubmissionStatistics.planGeneration = nextPlanGeneration;
    nextSubmissionStatistics.deviceGeneration = nextDeviceGeneration;

    static_assert(noexcept(m_packets.swap(nextPackets)), "packet reset publication must be non-throwing");
    static_assert(noexcept(m_latestAcceptedQueueTokens.swap(nextLatestAcceptedQueueTokens)), "accepted queue-frontier reset publication must be non-throwing");
    static_assert(IsNothrowMoveConstructible_V<LatestAcceptedQueueToken>);
    static_assert(IsNothrowDestructible_V<PacketRuntime>);

    NothrowScopedLock lock(m_mutex);
    m_packets.swap(nextPackets);
    m_latestAcceptedQueueTokens.swap(nextLatestAcceptedQueueTokens);
    nextPackets.clear();
    nextLatestAcceptedQueueTokens.clear();
    m_generation = nextGeneration;
    m_planGeneration = nextPlanGeneration;
    m_recordingAttemptGeneration = 0u;
    m_resetGeneration = nextResetGeneration;
    m_activeSubmissionBinding = {};
    m_submissionBindingResolved = false;
    m_deviceGeneration = nextDeviceGeneration;
    m_acceptedSubmissionCount = 0u;
    m_terminalPacketCount = 0u;
    m_acceptanceRevision = nextAcceptanceRevision;
    m_submissionStatistics = nextSubmissionStatistics;
    m_valid = true;
    return true;
}


b8 GpuGraphSubmissionTransaction::validFor(const GpuCompiledGraph::ReadView& planAccess)const noexcept{
    NothrowScopedLock lock(m_mutex);
    return validForLocked(planAccess);
}


b8 GpuGraphSubmissionTransaction::validForLocked(const GpuCompiledGraph::ReadView& planAccess)const noexcept{
    return m_valid && planAccess.valid() && m_generation == planAccess.generation() && m_planGeneration == planAccess.planGeneration() && m_deviceGeneration == planAccess.deviceGeneration() && m_packets.size() == planAccess.packetCount();
}


b8 GpuGraphSubmissionTransaction::hasUnresolvedSubmissionBinding(const GpuCompiledGraph& compiledGraph)const noexcept{
    GpuCompiledGraph::ReadView planAccess(compiledGraph);
    if(!planAccess.valid())
        return false;
    NothrowScopedLock lock(m_mutex);
    return validForLocked(planAccess) && m_recordingAttemptGeneration != 0u && m_activeSubmissionBinding.valid() && !m_submissionBindingResolved;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 GpuGraphSubmissionTransaction::waitForSubmissionPublicationAndHasAcceptedPacketsWithinSubmissionOperation()const noexcept{
    if(!SubmissionOperation::ActiveExclusiveFor(*this))
        return false;

    NothrowScopedLock lock(m_mutex);
    return m_valid && m_acceptedSubmissionCount != 0u;
}


b8 GpuGraphSubmissionTransaction::allPacketsTerminalLocked()const noexcept{
    return !m_packets.empty() && m_terminalPacketCount == m_packets.size();
}

b8 GpuGraphSubmissionTransaction::bindRecordingAttemptWithinSubmissionOperation(const GpuTaskGraph& graph, const GpuCompiledGraph& compiledGraph, const u64 recordingAttemptGeneration, const GpuRecordingAttemptScope* const preparationAttempt)noexcept{
    if(!SubmissionOperation::ActiveFor(*this) || recordingAttemptGeneration == 0u)
        return false;
    GpuCompiledGraph::ReadView planAccess(compiledGraph);
    if(!planAccess.valid())
        return false;

    NothrowScopedLock lock(m_mutex);
    const GpuGraphSubmissionBinding submissionBinding(m_transactionIdentity, m_resetGeneration);
    if(
        !validForLocked(planAccess)
        || !submissionBinding.valid()
        || (m_recordingAttemptGeneration != 0u && m_recordingAttemptGeneration != recordingAttemptGeneration)
        || (m_activeSubmissionBinding.valid() && m_activeSubmissionBinding != submissionBinding)
        || !graph.bindSubmissionTransaction(compiledGraph, recordingAttemptGeneration, submissionBinding, preparationAttempt)
    )
        return false;
    if(!m_activeSubmissionBinding.valid())
        m_submissionBindingResolved = false;
    m_recordingAttemptGeneration = recordingAttemptGeneration;
    m_activeSubmissionBinding = submissionBinding;
    m_submissionStatistics.recordingAttemptGeneration = recordingAttemptGeneration;
    return true;
}

b8 GpuGraphSubmissionTransaction::matchesRecordingAttemptBinding(const GpuTaskGraph& graph, const GpuCompiledGraph& compiledGraph, const u64 recordingAttemptGeneration, const GpuGraphSubmissionBinding& submissionBinding)const noexcept{
    GpuCompiledGraph::ReadView planAccess(compiledGraph);
    if(!planAccess.valid())
        return false;
    NothrowScopedLock lock(m_mutex);
    return
        recordingAttemptGeneration != 0u
        && validForLocked(planAccess)
        && m_recordingAttemptGeneration == recordingAttemptGeneration
        && m_activeSubmissionBinding == submissionBinding
        && graph.matchesSubmissionTransaction(compiledGraph, recordingAttemptGeneration, submissionBinding)
    ;
}

void GpuGraphSubmissionTransaction::resolveSubmissionBindingIfTerminalLocked(const GpuTaskGraph& graph, const GpuCompiledGraph& compiledGraph)noexcept{
    if(!m_activeSubmissionBinding.valid() || m_submissionBindingResolved || !allPacketsTerminalLocked())
        return;

    m_submissionBindingResolved = graph.resolveSubmissionTransaction(compiledGraph, m_recordingAttemptGeneration, m_activeSubmissionBinding);
    if(!m_submissionBindingResolved)
        FOUNDATION_FATAL_ASSERT_MSG(false, "terminal transaction packets must resolve their exact graph binding");
}

b8 GpuGraphSubmissionTransaction::beginPacketSubmission(const GpuTaskGraph& graph, const GpuCompiledGraph& compiledGraph, const GpuSubmissionPacketId packetID, const u64 recordingAttemptGeneration, GpuPacketSubmissionLease& outLease)noexcept{
    GpuPacketSubmissionLease* leasePtr = &outLease;
    return beginPacketSubmissionBatch(graph, compiledGraph, Span<const GpuSubmissionPacketId>(&packetID, 1u), recordingAttemptGeneration, &leasePtr) == 1u;
}

usize GpuGraphSubmissionTransaction::beginPacketSubmissionBatch(
    const GpuTaskGraph& graph,
    const GpuCompiledGraph& compiledGraph,
    const Span<const GpuSubmissionPacketId> packets,
    const u64 recordingAttemptGeneration,
    GpuPacketSubmissionLease* const* const outLeases
)noexcept{
    GpuCompiledGraph::ReadView planAccess(compiledGraph);
    if(!planAccess.valid() || packets.empty() || !outLeases)
        return 0u;

    usize validPrefix = 0u;
    while(validPrefix < packets.size()){
        if(!planAccess.validPacket(packets[validPrefix]) || !outLeases[validPrefix] || outLeases[validPrefix]->valid())
            break;
        ++validPrefix;
    }
    if(validPrefix == 0u)
        return 0u;

    b8 alreadyBound = false;
    GpuGraphSubmissionBinding submissionBinding;
    usize txClaimedCount = 0u;
    const auto claimTransactionPacketsLocked = [&]()noexcept{
        submissionBinding = m_activeSubmissionBinding;
        while(txClaimedCount < validPrefix){
            const GpuSubmissionPacketId packetID = packets[txClaimedCount];
            if(packetID.index >= m_packets.size())
                break;
            PacketRuntime& runtime = m_packets[packetID.index];
            if(runtime.state != PacketRuntimeState::Declared)
                break;
            runtime.state = PacketRuntimeState::Submitting;
            ++txClaimedCount;
        }
    };
    {
        NothrowScopedLock lock(m_mutex);
        if(!validForLocked(planAccess))
            return 0u;
        if(m_recordingAttemptGeneration != 0u){
            if(m_recordingAttemptGeneration != recordingAttemptGeneration || !m_activeSubmissionBinding.valid())
                return 0u;
            alreadyBound = true;
            claimTransactionPacketsLocked();
        }
    }
    if(!alreadyBound){
        if(!graph.packetReadyForSubmission(compiledGraph, planAccess, packets[0u], recordingAttemptGeneration))
            return 0u;
        if(!bindRecordingAttemptWithinSubmissionOperation(graph, compiledGraph, recordingAttemptGeneration))
            return 0u;
        {
            NothrowScopedLock lock(m_mutex);
            if(!validForLocked(planAccess) || m_recordingAttemptGeneration != recordingAttemptGeneration)
                return 0u;
            claimTransactionPacketsLocked();
        }
    }
    if(txClaimedCount == 0u)
        return 0u;

    const usize graphClaimedCount = graph.beginPacketSubmissionBatch(compiledGraph, planAccess, Span<const GpuSubmissionPacketId>(packets.data(), txClaimedCount), recordingAttemptGeneration, submissionBinding, outLeases);
    if(graphClaimedCount < txClaimedCount){
        NothrowScopedLock lock(m_mutex);
        if(validForLocked(planAccess)){
            for(usize rollbackIndex = graphClaimedCount; rollbackIndex < txClaimedCount; ++rollbackIndex){
                const GpuSubmissionPacketId packetID = packets[rollbackIndex];
                if(packetID.index < m_packets.size()){
                    PacketRuntime& runtime = m_packets[packetID.index];
                    if(runtime.state == PacketRuntimeState::Submitting)
                        runtime.state = PacketRuntimeState::Declared;
                }
            }
        }
    }
    return graphClaimedCount;
}

b8 GpuGraphSubmissionTransaction::acceptSubmittingPacket(
    GpuTaskGraph& graph,
    GpuPacketSubmissionLease& lease,
    const GpuCompiledGraph& compiledGraph,
    const GpuSubmissionPacketId packetID,
    const QueueSubmissionToken& token,
    const NativeSubmissionInfo& nativeSubmissionInfo,
    const NotNull<GpuTimingSubmissionTicket*>* const timingTickets,
    const usize timingTicketCount,
    const GpuTaskSubmissionDetail::TaskCallbackBindings<GpuTaskGraphTaskAcceptedCallback>& taskAcceptedCallbacks
){
    GpuCompiledGraph::ReadView planAccess(compiledGraph);
    const GpuCompiledPacketView packetView = planAccess.packet(packetID);
    const b8 submissionValid =
        planAccess.valid()
        && packetView.valid()
        && validFor(planAccess)
        && token.valid()
        && lease.valid()
        && lease.m_packet == packetID
        && lease.m_planGeneration == planAccess.planGeneration()
        && matchesRecordingAttemptBinding(graph, compiledGraph, lease.m_recordingAttemptGeneration, lease.m_submissionBinding)
    ;
    if(!submissionValid)
        FOUNDATION_FATAL_ASSERT_MSG(false, "native-accepted packet must retain its transaction submission lease");

    const GpuSubmissionPacket& packet = *packetView.plan;
    const GpuPhysicalQueueInfo* const queueInfo = planAccess.queueInfo(packet.queue);
    const b8 tokenValid = queueInfo && token.queue == queueInfo->queueClass && token.matchesPhysicalQueue(packet.queue.index, packet.queue.deviceGeneration);
    if(!tokenValid)
        FOUNDATION_FATAL_ASSERT_MSG(false, "native-accepted packet token must match its exact compiled physical queue");
    if(timingTicketCount != 0u && !timingTickets)
        FOUNDATION_FATAL_ASSERT_MSG(false, "native-accepted packet observer arrays must remain valid through publication");
    const GpuTaskId* const tasks = packetView.tasks;

    graph.beginPacketSubmissionAcceptance(compiledGraph, planAccess, packetID, token, lease);
    AcceptedPacketPublicationGuard publicationGuard(*this, graph, lease, compiledGraph, planAccess, packetID, token, nativeSubmissionInfo, timingTickets, timingTicketCount);

    b8 callbacksAccepted = true;
    b8 timingResolved = true;
    for(usize timingTicketIndex = 0u; timingTicketIndex < timingTicketCount; ++timingTicketIndex){
        if(!timingTickets[timingTicketIndex]->resolveSubmission(token))
            timingResolved = false;
    }
    if(!timingResolved)
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("GPU task graph: Accepted packet quarantined invalid timing query ownership"));

    graph.notifyPacketSubmissionAccepted(compiledGraph, planAccess, packetID, token, lease);
    for(u32 taskIndex = 0u; taskIndex < packet.taskCount; ++taskIndex){
        const GpuTaskGraphTaskAcceptedCallback* const callback = taskAcceptedCallbacks.find(tasks[taskIndex]);
        if(callback && !callback->invoke(callback->context, token))
            callbacksAccepted = false;
    }

    publicationGuard.complete();
    return callbacksAccepted;
}

b8 GpuGraphSubmissionTransaction::acceptSubmittingPacketBatch(
    const GpuCompiledGraph& compiledGraph,
    const Span<const GpuSubmissionPacketId> packets,
    const QueueSubmissionReceipt* const receipts,
    GpuPacketSubmissionLease* const* const leases,
    const NativeSubmissionInfo* const nativeSubmissionInfos,
    const NotNull<GpuTimingSubmissionTicket*>* const allTimingTickets,
    const usize* const timingTicketOffsets,
    const usize* const timingTicketCounts,
    const GpuTaskSubmissionDetail::TaskCallbackBindings<GpuTaskGraphTaskAcceptedCallback>& taskAcceptedCallbacks,
    GpuTaskGraph& graph,
    GpuSubmissionPacketId* const outFailedPacket
){
    GpuCompiledGraph::ReadView planAccess(compiledGraph);
    const b8 batchHeaderValid = !packets.empty() && planAccess.valid() && receipts != nullptr && leases != nullptr && nativeSubmissionInfos != nullptr && timingTicketOffsets != nullptr && timingTicketCounts != nullptr;
    if(!batchHeaderValid)
        FOUNDATION_FATAL_ASSERT_MSG(false, "native-accepted packet batch must retain its transaction submission leases");

    usize totalTimingTickets = 0u;
    {
        NothrowScopedLock lock(m_mutex);
        if(!validForLocked(planAccess) || m_recordingAttemptGeneration == 0u)
            FOUNDATION_FATAL_ASSERT_MSG(false, "native-accepted packet batch must retain its transaction recording attempt");
        for(usize packetIndex = 0u; packetIndex < packets.size(); ++packetIndex){
            const GpuSubmissionPacketId packetID = packets[packetIndex];
            const GpuCompiledPacketView packetView = planAccess.packet(packetID);
            const QueueSubmissionToken& token = receipts[packetIndex].token;
            const GpuPacketSubmissionLease* const leasePtr = leases[packetIndex];
            const b8 submissionValid =
                packetView.valid()
                && token.valid()
                && leasePtr != nullptr
                && leasePtr->valid()
                && leasePtr->m_packet == packetID
                && leasePtr->m_planGeneration == planAccess.planGeneration()
                && m_recordingAttemptGeneration == leasePtr->m_recordingAttemptGeneration
                && m_activeSubmissionBinding == leasePtr->m_submissionBinding
            ;
            if(!submissionValid)
                FOUNDATION_FATAL_ASSERT_MSG(false, "native-accepted packet must retain its transaction submission lease");
            const GpuSubmissionPacket& packet = *packetView.plan;
            const GpuPhysicalQueueInfo* const queueInfo = planAccess.queueInfo(packet.queue);
            const b8 tokenValid = queueInfo && token.queue == queueInfo->queueClass && token.matchesPhysicalQueue(packet.queue.index, packet.queue.deviceGeneration);
            if(!tokenValid)
                FOUNDATION_FATAL_ASSERT_MSG(false, "native-accepted packet token must match its exact compiled physical queue");
            const usize packetTimingCount = timingTicketCounts[packetIndex];
            if(packetTimingCount != 0u && !allTimingTickets)
                FOUNDATION_FATAL_ASSERT_MSG(false, "native-accepted packet observer arrays must remain valid through publication");
            totalTimingTickets += packetTimingCount;
        }
        if(totalTimingTickets == 0u && taskAcceptedCallbacks.empty()){
            if(graph.acceptPacketSubmissionBatchWithoutCallbacks(compiledGraph, planAccess, packets, receipts, leases)){
                commitAcceptedPacketBatchLocked(graph, compiledGraph, planAccess, packets, receipts, nativeSubmissionInfos);
                return true;
            }
        }
        else{
            const auto& firstLease = *leases[0u];
            if(!graph.matchesSubmissionTransaction(compiledGraph, firstLease.m_recordingAttemptGeneration, firstLease.m_submissionBinding))
                FOUNDATION_FATAL_ASSERT_MSG(false, "native-accepted packet batch must retain its exact graph submission binding");
        }
    }

    graph.beginPacketSubmissionAcceptanceBatch(compiledGraph, planAccess, packets, receipts, leases);

    class AcceptedBatchPublicationGuard final : NoCopy{
    public:
        AcceptedBatchPublicationGuard(
            GpuGraphSubmissionTransaction& transaction,
            GpuTaskGraph& graph,
            const GpuCompiledGraph& compiledGraph,
            const GpuCompiledGraph::ReadView& planAccess,
            const Span<const GpuSubmissionPacketId> packets,
            const QueueSubmissionReceipt* const receipts,
            GpuPacketSubmissionLease* const* const leases,
            const NativeSubmissionInfo* const nativeSubmissionInfos,
            const NotNull<GpuTimingSubmissionTicket*>* const allTimingTickets,
            const usize* const timingTicketOffsets,
            const usize* const timingTicketCounts
        )noexcept
            : m_transaction(transaction)
            , m_graph(graph)
            , m_compiledGraph(compiledGraph)
            , m_planAccess(planAccess)
            , m_packets(packets)
            , m_receipts(receipts)
            , m_leases(leases)
            , m_nativeSubmissionInfos(nativeSubmissionInfos)
            , m_allTimingTickets(allTimingTickets)
            , m_timingTicketOffsets(timingTicketOffsets)
            , m_timingTicketCounts(timingTicketCounts)
        {}
        ~AcceptedBatchPublicationGuard()noexcept{
            if(!m_active)
                return;
            for(usize index = m_cursor; index < m_packets.size(); ++index){
                const usize count = m_timingTicketCounts[index];
                m_transaction.abandonTimingTicketsWithoutCallbacks(count != 0u ? m_allTimingTickets + m_timingTicketOffsets[index] : nullptr, count);
            }
            publish();
        }


    public:
        void advance()noexcept{ ++m_cursor; }
        void complete()noexcept{
            if(!m_active)
                FOUNDATION_FATAL_ASSERT_MSG(false, "accepted batch publication guard may complete exactly once");
            publish();
        }


    private:
        void publish()noexcept{
            m_graph.completePacketSubmissionAcceptanceBatch(m_compiledGraph, m_planAccess, m_packets, m_leases);
            m_transaction.commitAcceptedPacketBatch(m_graph, m_compiledGraph, m_packets, m_receipts, m_nativeSubmissionInfos);
            m_active = false;
        }


    private:
        GpuGraphSubmissionTransaction& m_transaction;
        GpuTaskGraph& m_graph;
        const GpuCompiledGraph& m_compiledGraph;
        const GpuCompiledGraph::ReadView& m_planAccess;
        Span<const GpuSubmissionPacketId> m_packets;
        const QueueSubmissionReceipt* const m_receipts;
        GpuPacketSubmissionLease* const* const m_leases;
        const NativeSubmissionInfo* const m_nativeSubmissionInfos;
        const NotNull<GpuTimingSubmissionTicket*>* const m_allTimingTickets;
        const usize* const m_timingTicketOffsets;
        const usize* const m_timingTicketCounts;
        usize m_cursor = 0u;
        b8 m_active = true;
    };

    AcceptedBatchPublicationGuard publicationGuard(*this, graph, compiledGraph, planAccess, packets, receipts, leases, nativeSubmissionInfos, allTimingTickets, timingTicketOffsets, timingTicketCounts);
    b8 allCallbacksAccepted = true;
    for(usize packetIndex = 0u; packetIndex < packets.size(); ++packetIndex){
        const GpuSubmissionPacketId packetID = packets[packetIndex];
        const GpuCompiledPacketView packetView = planAccess.packet(packetID);
        const GpuSubmissionPacket& packet = *packetView.plan;
        const GpuTaskId* const tasks = packetView.tasks;
        const QueueSubmissionToken& token = receipts[packetIndex].token;
        const usize ticketOffset = timingTicketOffsets[packetIndex];
        const usize ticketCount = timingTicketCounts[packetIndex];

        b8 timingResolved = true;
        for(usize timingTicketIndex = 0u; timingTicketIndex < ticketCount; ++timingTicketIndex){
            if(!allTimingTickets[ticketOffset + timingTicketIndex]->resolveSubmission(token))
                timingResolved = false;
        }
        if(!timingResolved)
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("GPU task graph: Accepted packet quarantined invalid timing query ownership"));

        graph.notifyPacketSubmissionAccepted(compiledGraph, planAccess, packetID, token, *leases[packetIndex]);
        for(u32 taskIndex = 0u; taskIndex < packet.taskCount; ++taskIndex){
            const GpuTaskGraphTaskAcceptedCallback* const callback = taskAcceptedCallbacks.find(tasks[taskIndex]);
            if(callback && !callback->invoke(callback->context, token)){
                if(allCallbacksAccepted && outFailedPacket)
                    *outFailedPacket = packetID;
                allCallbacksAccepted = false;
            }
        }
        publicationGuard.advance();
    }
    publicationGuard.complete();
    return allCallbacksAccepted;
}

void GpuGraphSubmissionTransaction::commitAcceptedPacket(const GpuTaskGraph& graph, const GpuCompiledGraph& compiledGraph, const GpuSubmissionPacketId packetID, const QueueSubmissionToken& token, const NativeSubmissionInfo& nativeSubmissionInfo)noexcept{
    const QueueSubmissionReceipt receipt{ .token = token };
    commitAcceptedPacketBatch(graph, compiledGraph, Span<const GpuSubmissionPacketId>(&packetID, 1u), &receipt, &nativeSubmissionInfo);
}

void GpuGraphSubmissionTransaction::commitAcceptedPacketBatch(
    const GpuTaskGraph& graph,
    const GpuCompiledGraph& compiledGraph,
    const Span<const GpuSubmissionPacketId> packets,
    const QueueSubmissionReceipt* const receipts,
    const NativeSubmissionInfo* const nativeSubmissionInfos
)noexcept{
    GpuCompiledGraph::ReadView planAccess(compiledGraph);
    NothrowScopedLock lock(m_mutex);
    commitAcceptedPacketBatchLocked(graph, compiledGraph, planAccess, packets, receipts, nativeSubmissionInfos);
}

void GpuGraphSubmissionTransaction::commitAcceptedPacketBatchLocked(
    const GpuTaskGraph& graph,
    const GpuCompiledGraph& compiledGraph,
    const GpuCompiledGraph::ReadView& planAccess,
    const Span<const GpuSubmissionPacketId> packets,
    const QueueSubmissionReceipt* const receipts,
    const NativeSubmissionInfo* const nativeSubmissionInfos
)noexcept{
    if(!validForLocked(planAccess) || packets.empty() || !receipts || !nativeSubmissionInfos)
        FOUNDATION_FATAL_ASSERT_MSG(false, "accepted packet batch commit must retain its exact transaction and compiled packets");

    for(usize packetIndex = 0u; packetIndex < packets.size(); ++packetIndex){
        const GpuSubmissionPacketId packetID = packets[packetIndex];
        const QueueSubmissionToken& token = receipts[packetIndex].token;
        const NativeSubmissionInfo& nativeSubmissionInfo = nativeSubmissionInfos[packetIndex];
        const GpuCompiledPacketView packetView = planAccess.packet(packetID);
        if(!packetView.valid() || packetID.index >= m_packets.size())
            FOUNDATION_FATAL_ASSERT_MSG(false, "accepted packet commit must retain its exact transaction and compiled packet");
        const GpuSubmissionPacket& packet = *packetView.plan;
        const GpuPhysicalQueueInfo* const queueInfo = planAccess.queueInfo(packet.queue);
        if(!queueInfo || queueInfo->queueClass >= CommandQueue::kCount)
            FOUNDATION_FATAL_ASSERT_MSG(false, "accepted packet commit must retain its compiled physical queue");
        PacketRuntime& runtime = m_packets[packetID.index];
        if(runtime.state != PacketRuntimeState::Submitting)
            FOUNDATION_FATAL_ASSERT_MSG(false, "accepted packet commit requires the exact submitting transaction packet");
        runtime.state = PacketRuntimeState::Accepted;
        runtime.token = token;
        ++m_terminalPacketCount;
        runtime.nativeCommandListCount = nativeSubmissionInfo.commandListCount;
        runtime.plannedWaitTokenCount = nativeSubmissionInfo.plannedWaitTokenCount;
        runtime.sameQueueWaitElisionCount = nativeSubmissionInfo.sameQueueWaitElisionCount;
        runtime.timelineWaitCount = nativeSubmissionInfo.timelineWaitCount;
        runtime.mergedTimelineWaitCount = nativeSubmissionInfo.mergedTimelineWaitCount;
        runtime.inheritedTimelineWaitElisionCount = nativeSubmissionInfo.inheritedTimelineWaitElisionCount;
        runtime.submissionSeconds = nativeSubmissionInfo.submissionSeconds;

        if(m_acceptedSubmissionCount >= m_packets.size())
            FOUNDATION_FATAL_ASSERT_MSG(false, "accepted packet count cannot exceed the transaction packet count");
        ++m_acceptedSubmissionCount;

        ++m_submissionStatistics.acceptedPacketCount;
        m_submissionStatistics.acceptedTaskCount += packet.taskCount;
        ++m_submissionStatistics.nativeSubmissionCount;
        m_submissionStatistics.nativeCommandListCount += nativeSubmissionInfo.commandListCount;
        m_submissionStatistics.plannedWaitTokenCount += nativeSubmissionInfo.plannedWaitTokenCount;
        m_submissionStatistics.sameQueueWaitElisionCount += nativeSubmissionInfo.sameQueueWaitElisionCount;
        m_submissionStatistics.timelineWaitCount += nativeSubmissionInfo.timelineWaitCount;
        m_submissionStatistics.mergedTimelineWaitCount += nativeSubmissionInfo.mergedTimelineWaitCount;
        m_submissionStatistics.inheritedTimelineWaitElisionCount += nativeSubmissionInfo.inheritedTimelineWaitElisionCount;
        m_submissionStatistics.submissionSeconds = VectorDoubleGetX(VectorDoubleAdd(VectorDoubleReplicate(m_submissionStatistics.submissionSeconds), VectorDoubleReplicate(nativeSubmissionInfo.submissionSeconds)));
        if(packet.joinsAcceptedQueueFrontier)
            ++m_submissionStatistics.acceptedFrontierSubmissionCount;
        if(packet.isRecoverySubmission)
            ++m_submissionStatistics.recoverySubmissionCount;

        const usize queueClassIndex = static_cast<usize>(queueInfo->queueClass);
        ++m_submissionStatistics.nativeSubmissionCountByQueueClass[queueClassIndex];
        m_submissionStatistics.nativeCommandListCountByQueueClass[queueClassIndex] += nativeSubmissionInfo.commandListCount;
        m_submissionStatistics.timelineWaitCountByQueueClass[queueClassIndex] += nativeSubmissionInfo.timelineWaitCount;

        b8 foundLatestQueue = false;
        for(LatestAcceptedQueueToken& latest : m_latestAcceptedQueueTokens){
            if(latest.queue == packet.queue){
                const b8 latestMatchesQueue = latest.token.valid() && latest.token.queue == token.queue && latest.token.matchesPhysicalQueue(packet.queue.index, packet.queue.deviceGeneration);
                if(!latestMatchesQueue)
                    FOUNDATION_FATAL_ASSERT_MSG(false, "accepted queue frontier token must preserve its exact physical queue identity");
                if(token.value > latest.token.value)
                    latest.token = token;
                foundLatestQueue = true;
                break;
            }
        }
        if(!foundLatestQueue){
            if(m_latestAcceptedQueueTokens.size() >= m_latestAcceptedQueueTokens.capacity())
                FOUNDATION_FATAL_ASSERT_MSG(false, "accepted queue frontier storage must be reserved before native submission");
            static_assert(IsNothrowMoveConstructible_V<LatestAcceptedQueueToken>);
            m_latestAcceptedQueueTokens.push_back(LatestAcceptedQueueToken{ .queue = packet.queue, .token = token, });
        }
    }
    m_acceptanceRevision = GpuPacketRuntimeDetail::AllocateAcceptanceRevision();
    resolveSubmissionBindingIfTerminalLocked(graph, compiledGraph);
}

void GpuGraphSubmissionTransaction::abandonTimingTicketsWithoutCallbacks(const NotNull<GpuTimingSubmissionTicket*>* const timingTickets, const usize timingTicketCount)noexcept{
    if(timingTicketCount != 0u && !timingTickets)
        FOUNDATION_FATAL_ASSERT_MSG(false, "accepted packet cleanup requires its timing ticket array");
    for(usize timingTicketIndex = 0u; timingTicketIndex < timingTicketCount; ++timingTicketIndex){
        timingTickets[timingTicketIndex]->abandonWithoutCallbacks();
    }
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

