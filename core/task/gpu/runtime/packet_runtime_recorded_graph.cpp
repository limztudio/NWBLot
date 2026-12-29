// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "packet_runtime_recorded_graph.h"

#include <global/simd/vector_arithmetic.h>

#include "packet_runtime.h"
#include "packet_runtime_internal.h"
#include <core/task/gpu/graph/task_graph.h>

#include <core/graphics/backend_selection/backend.h>
#include <core/graphics/timing/gpu_timing.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


f64 GpuTaskGraphRecordingStatistics::readyFrontierWorkerUtilization()const noexcept{
    if(!(readyFrontierWorkerCapacitySeconds > 0.0))
        return 0.0;
    const SIMDVectorDouble ratio = VectorDoubleDivide(VectorDoubleReplicate(readyFrontierWorkerBusySeconds), VectorDoubleReplicate(readyFrontierWorkerCapacitySeconds));
    const SIMDVectorDouble clampedLow = VectorDoubleSelect(ratio, VectorDoubleZero(), VectorDoubleLess(ratio, VectorDoubleZero()));
    const SIMDVectorDouble one = VectorDoubleSplatOne();
    return VectorDoubleGetX(VectorDoubleSelect(clampedLow, one, VectorDoubleGreater(clampedLow, one)));
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


usize GpuRecordedGraph::PacketRecordingScratch::CommandListBucketIndex(const CommandListParameters& parameters)noexcept{
    usize hash = parameters.physicalQueue.index;
    hash = (hash * 1315423911u) ^ static_cast<usize>(parameters.queueType);
    hash = (hash * 1315423911u) ^ static_cast<usize>(parameters.recordingWorkerDomain);
    hash = (hash * 1315423911u) ^ static_cast<usize>(parameters.recordingWorkerIndex);
    return (hash ^ (hash >> 4u)) & (s_CommandListBucketCount - 1u);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 GpuRecordedGraph::PacketRecordingScratch::ensureValid(GraphicsArena& arena){
    if(!stateFanInScratchArena){
        stateFanInScratchArena = MakeGlobalUnique<Alloc::ScratchArena>(arena, GpuPacketRuntimeDetail::s_PacketStateFanInScratchArena);
    }
    return stateFanInScratchArena != nullptr;
}


Expected<CommandListHandle> GpuRecordedGraph::PacketRecordingScratch::acquireCommandList(Device& device, const CommandListParameters& parameters){
    const u16 deviceGeneration = device.getDeviceGeneration();
    if(commandListCacheDeviceGeneration != deviceGeneration){
        if(!commandLists.empty()){
            usize writeIndex = 0u;
            for(usize readIndex = 0u; readIndex < commandLists.size(); ++readIndex){
                if(commandLists[readIndex].parameters.physicalQueue.deviceGeneration == deviceGeneration){
                    if(writeIndex != readIndex)
                        commandLists[writeIndex] = Move(commandLists[readIndex]);
                    ++writeIndex;
                }
            }
            commandLists.resize(writeIndex);
            commandListBucketHeads.fill(s_InvalidCommandListIndex);
            commandListBucketCursors.fill(s_InvalidCommandListIndex);
            for(usize idx = 0u; idx < commandLists.size(); ++idx){
                const usize entryBucket = CommandListBucketIndex(commandLists[idx].parameters);
                commandLists[idx].nextInBucket = commandListBucketHeads[entryBucket];
                commandListBucketHeads[entryBucket] = static_cast<u32>(idx);
                commandListBucketCursors[entryBucket] = static_cast<u32>(idx);
            }
        }
        commandListCacheDeviceGeneration = deviceGeneration;
    }

    const usize bucket = CommandListBucketIndex(parameters);
    const u32 head = commandListBucketHeads[bucket];
    if(head != s_InvalidCommandListIndex){
        u32 cursor = commandListBucketCursors[bucket];
        if(cursor == s_InvalidCommandListIndex)
            cursor = head;
        const u32 start = cursor;
        do{
            CachedCommandList& cached = commandLists[cursor];
            const u32 next = cached.nextInBucket != s_InvalidCommandListIndex ? cached.nextInBucket : head;
            if(
                cached.parameters.physicalQueue == parameters.physicalQueue
                && cached.parameters.queueType == parameters.queueType
                && cached.parameters.recordingWorkerDomain == parameters.recordingWorkerDomain
                && cached.parameters.recordingWorkerIndex == parameters.recordingWorkerIndex
                && cached.commandList->getReferenceCount() == 1u
            ){
                AtomicThreadFence(MemoryOrder::acquire);
                commandListBucketCursors[bucket] = next;
                return cached.commandList;
            }
            cursor = next;
        }while(cursor != start);
    }

    auto created = device.createCommandList(parameters);
    if(!created)
        return MakeUnexpected(created.error());
    const u32 newIndex = static_cast<u32>(commandLists.size());
    commandLists.push_back({ parameters, *created, head });
    commandListBucketHeads[bucket] = newIndex;
    commandListBucketCursors[bucket] = newIndex;
    if(parameters.physicalQueue.deviceGeneration != deviceGeneration)
        commandListCacheDeviceGeneration = 0u;
    return Move(*created);
}

void GpuRecordedGraph::PacketRecordingScratch::clearCommandListCache()noexcept{
    commandLists.clear();
    commandListBucketHeads.fill(s_InvalidCommandListIndex);
    commandListBucketCursors.fill(s_InvalidCommandListIndex);
    commandListCacheDeviceGeneration = 0u;
}

void GpuRecordedGraph::PacketRecordingScratch::reset()noexcept{
    initialStateSeed.reset();
    stateSubsetScratch.reset();
    stateMergeScratch.reset();
    externalBaseStateSeed.reset();
    externalMergedStateSeed.reset();
    for(CommandListResourceStateHandoff& subset : seedSubsetBatch)
        subset.reset();
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


void GpuRecordedGraph::RetireStorageWithoutCallbacks(ArtifactStorage& storage)noexcept{
    static_assert(IsNothrowDestructible_V<GpuRecordedPacket>);
    static_assert(IsNothrowDestructible_V<GpuTimingSubmissionTicket>);
    static_assert(IsNothrowDestructible_V<CommandListResourceStateHandoff>);
    static_assert(IsNothrowDestructible_V<PacketRecordingScratch>);

    if(storage.retired)
        return;

    const usize activePacketCount = Min(storage.packetCount, storage.packets.size());
    for(usize packetIndex = 0u; packetIndex < activePacketCount; ++packetIndex){
        GpuRecordedPacket& packet = storage.packets[packetIndex];
        const usize cmdListCount = Min<usize>(packet.commandListCount, GpuRecordedPacket::s_MaxCommandLists);
        for(usize cmdIndex = 0u; cmdIndex < cmdListCount; ++cmdIndex){
            packet.ownedCommandLists[cmdIndex].reset();
            packet.commandLists[cmdIndex] = nullptr;
            packet.commandListRecordingLeaseSerials[cmdIndex] = 0u;
        }
        packet.packet = {};
        packet.taskCount = 0u;
        packet.barrierCount = 0u;
        packet.commandListAcquisitionSeconds = 0.0;
        packet.graphBarrierRecordingSeconds = 0.0;
        packet.taskRecordSeconds = 0.0;
        packet.recordingBeginNanoseconds = 0u;
        packet.recordingEndNanoseconds = 0u;
        packet.recordingSeconds = 0.0;
        packet.recordingWorkerDomain = 0u;
        packet.recordingWorkerIndex = 0u;
        packet.commandListCount = 0u;
    }
    const usize overlapCount = Min(storage.packetCount, storage.packetRecordingOverlaps.size());
    for(usize index = 0u; index < overlapCount; ++index)
        storage.packetRecordingOverlaps[index] = 0u;
    for(GlobalUniquePtr<GpuTimingSubmissionTicket>& ticket : storage.packetTimingTickets){
        static_assert(noexcept(ticket->abandonWithoutCallbacks()));
        if(ticket)
            ticket->abandonWithoutCallbacks();
    }
    const usize stateSeedCount = Min(storage.packetCount, storage.packetStateSeeds.size());
    for(usize index = 0u; index < stateSeedCount; ++index){
        static_assert(noexcept(storage.packetStateSeeds[index].reset()));
        storage.packetStateSeeds[index].reset();
    }
    storage.timingRecorder = nullptr;
    storage.graphIdentity = nullptr;
    storage.recordingElapsedSeconds = 0.0;
    storage.readyFrontierElapsedSeconds = 0.0;
    storage.readyFrontierWorkerBusySeconds = 0.0;
    storage.readyFrontierWorkerCapacitySeconds = 0.0;
    storage.packetCount = 0u;
    storage.compiledObjectIdentity = 0u;
    storage.generation = 0u;
    storage.planGeneration = 0u;
    storage.recordingAttemptGeneration = 0u;
    storage.deviceGeneration = 0u;
    storage.valid = false;
    storage.retired = true;
}

GpuRecordedGraph::GpuRecordedGraph(GraphicsArena& arena)noexcept
    : m_arena(arena)
    , m_activeStorage(MakeGlobalUnique<ArtifactStorage>(arena, arena))
    , m_candidateStorage(MakeGlobalUnique<ArtifactStorage>(arena, arena))
    , m_serialRecordingScratch(arena)
    , m_workerRecordingScratch(arena)
    , m_reusableTimingTickets(arena)
{}


GpuRecordedGraph::~GpuRecordedGraph()noexcept{
    FOUNDATION_FATAL_ASSERT_MSG(!ArtifactOperation::ActiveFor(*this), "GpuRecordedGraph destruction requires active artifact operations to finish first");

    if(ArtifactOperation::Active() || GpuGraphSubmissionTransaction::SubmissionOperation::Active()){
        ArtifactOperation artifactOperation(*this, ArtifactOperationMode::Exclusive);
        FOUNDATION_FATAL_ASSERT_MSG(artifactOperation.valid(), "nested GpuRecordedGraph destruction cannot wait for active artifact operations");

        if(m_activeStorage)
            revokeCommandListPublicationsWithoutCallbacks(*m_activeStorage);
        return;
    }

    u32 operationState = m_operationState.load(MemoryOrder::acquire);
    for(;;){
        if((operationState & s_ArtifactOperationWriterBit) != 0u){
            GpuPacketRuntimeDetail::WaitAtomicStateValue(m_operationState, operationState, m_operationWaiters);
            operationState = m_operationState.load(MemoryOrder::acquire);
            continue;
        }
        if(m_operationState.compare_exchange_weak(operationState, operationState | s_ArtifactOperationWriterBit, MemoryOrder::acq_rel, MemoryOrder::acquire)){
            operationState |= s_ArtifactOperationWriterBit;
            break;
        }
    }
    while((operationState & s_ArtifactOperationReaderMask) != 0u){
        GpuPacketRuntimeDetail::WaitAtomicStateValue(m_operationState, operationState, m_operationWaiters);
        operationState = m_operationState.load(MemoryOrder::acquire);
    }
    FOUNDATION_ASSERT(operationState == s_ArtifactOperationWriterBit);

    if(m_activeStorage)
        revokeCommandListPublicationsWithoutCallbacks(*m_activeStorage);
    m_operationState.store(0u, MemoryOrder::release);
    GpuPacketRuntimeDetail::NotifyAllIfWaiting(m_operationState, m_operationWaiters);
}


b8 GpuRecordedGraph::tryReset(const GpuCompiledGraph& compiledGraph){
    if(ArtifactOperation::ActiveFor(*this))
        return false;

    ArtifactOperation artifactOperation(*this, ArtifactOperationMode::Exclusive);
    if(!artifactOperation.valid())
        return false;
    GpuCompiledGraph::ReadView planAccess(compiledGraph);
    if(!planAccess.valid())
        return false;
    if(!m_activeStorage || !m_candidateStorage)
        return false;

    if(m_activeStorage->recordingAttemptGeneration != 0u){
        if(m_activeStorage->compiledObjectIdentity != planAccess.objectIdentity())
            return false;
        if(compiledGraph.matchesActiveAttemptIdentity(m_activeStorage->graphIdentity, m_activeStorage->compiledObjectIdentity, m_activeStorage->planGeneration, m_activeStorage->recordingAttemptGeneration, planAccess))
            return false;
    }
    if(!prepareResetStorageCandidate(compiledGraph, planAccess))
        return false;
    publishStorageCandidate(nullptr, compiledGraph, planAccess, 0u, artifactOperation);
    return true;
}


void GpuRecordedGraph::reset(const GpuCompiledGraph& compiledGraph){
    if(tryReset(compiledGraph))
        return;

    FOUNDATION_FATAL_ASSERT_MSG(false, "GpuRecordedGraph::reset requires a valid matching plan and a resolved recording attempt");
}

b8 GpuRecordedGraph::releaseCommandListCache()noexcept{
    if(ArtifactOperation::ActiveFor(*this))
        return false;
    ArtifactOperation artifactOperation(*this, ArtifactOperationMode::Exclusive);
    if(!artifactOperation.valid())
        return false;
    m_serialRecordingScratch.clearCommandListCache();
    for(PacketRecordingScratch& scratch : m_workerRecordingScratch)
        scratch.clearCommandListCache();
    return true;
}

b8 GpuRecordedGraph::validFor(const GpuCompiledGraph& compiledGraph, const GpuCompiledGraph::ReadView& planAccess)const noexcept{
    if(!planAccess.validFor(compiledGraph))
        return false;
    ArtifactOperation artifactOperation(*this, ArtifactOperationMode::Read);
    if(!artifactOperation.valid())
        return false;
    return validForWithinArtifactOperation(compiledGraph, planAccess, artifactOperation);
}

b8 GpuRecordedGraph::validFor(const GpuTaskGraph& graph, const GpuTaskGraph::DeclarationReadView& declarationAccess, const GpuCompiledGraph& compiledGraph, const GpuCompiledGraph::ReadView& planAccess)const noexcept{
    if(!declarationAccess.validFor(graph) || !planAccess.validFor(declarationAccess))
        return false;
    ArtifactOperation artifactOperation(*this, ArtifactOperationMode::Read);
    if(!artifactOperation.valid())
        return false;
    return validForWithinArtifactOperation(graph, declarationAccess, compiledGraph, planAccess, artifactOperation);
}

u64 GpuRecordedGraph::recordingAttemptGeneration()const noexcept{
    ArtifactOperation artifactOperation(*this, ArtifactOperationMode::Read);
    return artifactOperation.valid() && m_activeStorage ? m_activeStorage->recordingAttemptGeneration : 0u;
}

Optional<GpuRecordedPacket> GpuRecordedGraph::packetSnapshot(const GpuSubmissionPacketId& packet)const noexcept{
    ArtifactOperation artifactOperation(*this, ArtifactOperationMode::Read);
    if(!artifactOperation.valid())
        return {};
    const GpuRecordedPacket* const recordedPacket = findWithinArtifactOperation(packet, artifactOperation);
    static_assert(noexcept(GpuRecordedPacket(*recordedPacket)));
    return recordedPacket ? Optional<GpuRecordedPacket>(*recordedPacket) : Optional<GpuRecordedPacket>();
}

void GpuRecordedGraph::revokeCommandListPublicationsWithoutCallbacks(ArtifactStorage& storage)noexcept{
    const usize packetCount = Min(storage.packetCount, storage.packets.size());
    for(usize packetIndex = 0u; packetIndex < packetCount; ++packetIndex){
        GpuRecordedPacket& packet = storage.packets[packetIndex];
        const usize commandListCount = Min<usize>(packet.commandListCount, GpuRecordedPacket::s_MaxCommandLists);
        for(usize commandListIndex = 0u; commandListIndex < commandListCount; ++commandListIndex){
            CommandList* const commandList = packet.ownedCommandLists[commandListIndex].get();
            if(commandList){
                commandList->revokeGraphRecordingPublication(packet.commandListRecordingLeaseSerials[commandListIndex]);
            }
        }
    }
}

b8 GpuRecordedGraph::prepareStorageCandidateLayout(const GpuCompiledGraph& compiledGraph, const GpuCompiledGraph::ReadView& planAccess){
    if(!planAccess.validFor(compiledGraph) || !m_candidateStorage)
        return false;

    ArtifactStorage& candidate = *m_candidateStorage;
    if(!candidate.retired)
        RetireStorageWithoutCallbacks(candidate);

    const usize packetCount = planAccess.packetCount();
    if(candidate.packets.size() < packetCount)
        candidate.packets.resize(packetCount);
    if(candidate.packetRecordingOverlaps.size() < packetCount)
        candidate.packetRecordingOverlaps.resize(packetCount);
    if(candidate.packetTimingTickets.size() < packetCount)
        candidate.packetTimingTickets.resize(packetCount);
    while(candidate.packetStateSeeds.size() < packetCount)
        candidate.packetStateSeeds.emplace_back(m_arena);
    if(!m_serialRecordingScratch.ensureValid(m_arena))
        return false;

    for(usize packetIndex = 0u; packetIndex < packetCount; ++packetIndex){
        const GpuSubmissionPacketId packetID = planAccess.packetIdAt(packetIndex);
        FOUNDATION_ASSERT(planAccess.validPacket(packetID));

        candidate.packets[packetIndex].packet = packetID;
        candidate.packetRecordingOverlaps[packetIndex] = 0u;
    }

    candidate.timingRecorder = nullptr;
    candidate.packetCount = packetCount;
    candidate.compiledObjectIdentity = planAccess.objectIdentity();
    candidate.generation = planAccess.generation();
    candidate.planGeneration = planAccess.planGeneration();
    candidate.deviceGeneration = planAccess.deviceGeneration();
    candidate.retired = false;
    return true;
}

b8 GpuRecordedGraph::prepareResetStorageCandidate(const GpuCompiledGraph& compiledGraph, const GpuCompiledGraph::ReadView& planAccess){
    if(!prepareStorageCandidateLayout(compiledGraph, planAccess))
        return false;

    ArtifactStorage& candidate = *m_candidateStorage;
    for(GlobalUniquePtr<GpuTimingSubmissionTicket>& ticket : candidate.packetTimingTickets){
        if(ticket)
            m_reusableTimingTickets.push_back(Move(ticket));
    }
    candidate.valid = true;
    return true;
}

b8 GpuRecordedGraph::prepareRecordingStorageCandidate(const GpuCompiledGraph& compiledGraph, const GpuCompiledGraph::ReadView& planAccess, GpuTimingRecorder* const timingRecorder){
    if(!prepareStorageCandidateLayout(compiledGraph, planAccess))
        return false;

    ArtifactStorage& candidate = *m_candidateStorage;
    b8 recordsTiming = false;
    for(usize packetIndex = 0u; packetIndex < candidate.packetCount; ++packetIndex){
        const GpuSubmissionPacketId packetID = planAccess.packetIdAt(packetIndex);
        const GpuCompiledPacketView packetView = planAccess.packet(packetID);
        if(!packetView.valid())
            return false;
        const GpuSubmissionPacket& packetPlan = *packetView.plan;
        recordsTiming = recordsTiming || packetPlan.recordsTiming;
        if(packetPlan.recordsTiming && !timingRecorder)
            return false;
        if(packetPlan.recordsTiming){
            GlobalUniquePtr<GpuTimingSubmissionTicket>& ticket = candidate.packetTimingTickets[packetIndex];
            if(!ticket && !m_reusableTimingTickets.empty()){
                ticket = Move(m_reusableTimingTickets.back());
                m_reusableTimingTickets.pop_back();
            }
            if(ticket && !ticket->resetForRecordingReuse(*timingRecorder))
                ticket.reset();
            if(!ticket)
                ticket = MakeGlobalUnique<GpuTimingSubmissionTicket>(m_arena, *timingRecorder);
            if(!candidate.packetTimingTickets[packetIndex])
                return false;
        }
        else{
            GlobalUniquePtr<GpuTimingSubmissionTicket>& ticket = candidate.packetTimingTickets[packetIndex];
            if(ticket)
                m_reusableTimingTickets.push_back(Move(ticket));
        }
    }
    for(usize packetIndex = candidate.packetCount; packetIndex < candidate.packetTimingTickets.size(); ++packetIndex){
        GlobalUniquePtr<GpuTimingSubmissionTicket>& ticket = candidate.packetTimingTickets[packetIndex];
        if(ticket)
            m_reusableTimingTickets.push_back(Move(ticket));
    }

    candidate.timingRecorder = recordsTiming ? timingRecorder : nullptr;
    candidate.valid = true;
    return true;
}

void GpuRecordedGraph::publishStorageCandidate(const GpuTaskGraph* const graphIdentity, const GpuCompiledGraph& compiledGraph, const GpuCompiledGraph::ReadView& planAccess, const u64 recordingAttemptGeneration, const ArtifactOperation& artifactAccess)noexcept{
    const b8 candidateValid = planAccess.validFor(compiledGraph)
        && ArtifactOperation::ActiveExclusiveFor(*this)
        && artifactAccess.exclusiveFor(*this)
        && m_activeStorage
        && m_candidateStorage
        && m_candidateStorage->valid
        && m_candidateStorage->compiledObjectIdentity == planAccess.objectIdentity()
        && m_candidateStorage->generation == planAccess.generation()
        && m_candidateStorage->planGeneration == planAccess.planGeneration()
        && m_candidateStorage->deviceGeneration == planAccess.deviceGeneration()
    ;
    FOUNDATION_FATAL_ASSERT_MSG(candidateValid, "recorded artifact publication requires one complete exact-plan candidate");

    m_candidateStorage->graphIdentity = graphIdentity;
    m_candidateStorage->recordingAttemptGeneration = recordingAttemptGeneration;
    revokeCommandListPublicationsWithoutCallbacks(*m_activeStorage);
    static_assert(noexcept(Swap(m_activeStorage, m_candidateStorage)), "artifact owner publication must be non-throwing");
    Swap(m_activeStorage, m_candidateStorage);
    RetireStorageWithoutCallbacks(*m_candidateStorage);
}

b8 GpuRecordedGraph::validForWithinArtifactOperation(const GpuCompiledGraph& compiledGraph, const GpuCompiledGraph::ReadView& planAccess, const ArtifactOperation& artifactAccess)const noexcept{
    const ArtifactStorage* const storage = m_activeStorage.get();
    return
        planAccess.validFor(compiledGraph)
        && artifactAccess.validFor(*this)
        && storage
        && storage->valid
        && storage->compiledObjectIdentity == planAccess.objectIdentity()
        && storage->generation == planAccess.generation()
        && storage->planGeneration == planAccess.planGeneration()
        && storage->deviceGeneration == planAccess.deviceGeneration()
        && storage->packetCount == planAccess.packetCount()
        && storage->packets.size() >= storage->packetCount
        && storage->packetRecordingOverlaps.size() >= storage->packetCount
        && storage->packetTimingTickets.size() >= storage->packetCount
        && storage->packetStateSeeds.size() >= storage->packetCount
    ;
}

b8 GpuRecordedGraph::validForWithinArtifactOperation(
    const GpuTaskGraph& graph,
    const GpuTaskGraph::DeclarationReadView& declarationAccess,
    const GpuCompiledGraph& compiledGraph,
    const GpuCompiledGraph::ReadView& planAccess,
    const ArtifactOperation& artifactAccess
)const noexcept{
    const ArtifactStorage* const storage = m_activeStorage.get();
    return
        declarationAccess.validFor(graph)
        && planAccess.validFor(declarationAccess)
        && validForWithinArtifactOperation(compiledGraph, planAccess, artifactAccess)
        && storage->graphIdentity == &graph
        && storage->recordingAttemptGeneration != 0u
    ;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


void GpuRecordedGraph::discardPacketTimingTicket(const GpuSubmissionPacketId& packet, const ArtifactOperation& artifactAccess){
    GpuTimingSubmissionTicket* const ticket = packetTimingTicket(packet, artifactAccess);
    if(!ticket)
        return;
    ticket->discard();
    m_activeStorage->packetTimingTickets[packet.index].reset();
}

void GpuRecordedGraph::abandonPacketTimingTicketWithoutCallbacks(const GpuSubmissionPacketId& packet, const ArtifactOperation& artifactAccess)noexcept{
    GpuTimingSubmissionTicket* const ticket = packetTimingTicket(packet, artifactAccess);
    if(!ticket)
        return;
    ticket->abandonWithoutCallbacks();
    m_activeStorage->packetTimingTickets[packet.index].reset();
}

GpuTimingSubmissionTicket* GpuRecordedGraph::packetTimingTicket(const GpuSubmissionPacketId& packet, const ArtifactOperation& artifactAccess)const noexcept{
    const ArtifactStorage* const storage = m_activeStorage.get();
    if(!artifactAccess.validFor(*this) || !storage || !storage->valid || !packet.valid() || packet.generation != storage->planGeneration || packet.index >= storage->packetCount)
        return nullptr;
    return storage->packetTimingTickets[packet.index].get();
}

CommandListResourceStateHandoff* GpuRecordedGraph::packetStateSeed(const GpuSubmissionPacketId& packet, const ArtifactOperation& artifactAccess)noexcept{
    ArtifactStorage* const storage = m_activeStorage.get();
    if(!artifactAccess.validFor(*this) || !storage || !storage->valid || !packet.valid() || packet.generation != storage->planGeneration || packet.index >= storage->packetCount)
        return nullptr;
    return &storage->packetStateSeeds[packet.index];
}

const CommandListResourceStateHandoff* GpuRecordedGraph::packetStateSeed(const GpuSubmissionPacketId& packet, const ArtifactOperation& artifactAccess)const noexcept{
    const ArtifactStorage* const storage = m_activeStorage.get();
    if(!artifactAccess.validFor(*this) || !storage || !storage->valid || !packet.valid() || packet.generation != storage->planGeneration || packet.index >= storage->packetCount)
        return nullptr;
    return &storage->packetStateSeeds[packet.index];
}

b8 GpuRecordedGraph::ensureWorkerRecordingScratch(const usize slotCount, const ArtifactOperation& artifactAccess){
    if(!artifactAccess.exclusiveFor(*this))
        return false;
    while(m_workerRecordingScratch.size() < slotCount)
        m_workerRecordingScratch.emplace_back(m_arena);
    for(usize slotIndex = 0u; slotIndex < slotCount; ++slotIndex){
        if(!m_workerRecordingScratch[slotIndex].ensureValid(m_arena))
            return false;
    }
    return true;
}

GpuRecordedGraph::PacketRecordingScratch* GpuRecordedGraph::workerRecordingScratch(const usize slotIndex, const ArtifactOperation& artifactAccess)noexcept{
    if(!artifactAccess.exclusiveFor(*this) || !m_activeStorage || !m_activeStorage->valid || slotIndex >= m_workerRecordingScratch.size())
        return nullptr;
    return &m_workerRecordingScratch[slotIndex];
}

GpuRecordedGraph::PacketRecordingScratch* GpuRecordedGraph::serialRecordingScratch(const ArtifactOperation& artifactAccess)noexcept{
    return artifactAccess.exclusiveFor(*this) && m_activeStorage && m_activeStorage->valid ? &m_serialRecordingScratch : nullptr;
}

GpuRecordedPacket* GpuRecordedGraph::packetStorage(const GpuSubmissionPacketId& packet, const ArtifactOperation& artifactAccess)noexcept{
    ArtifactStorage* const storage = m_activeStorage.get();
    if(!artifactAccess.exclusiveFor(*this) || !storage || !storage->valid || !packet.valid() || packet.generation != storage->planGeneration || packet.index >= storage->packetCount)
        return nullptr;
    return &storage->packets[packet.index];
}

void GpuRecordedGraph::clearPacketPublicationWithoutCallbacks(const GpuSubmissionPacketId& packet, const ArtifactOperation& artifactAccess)noexcept{
    GpuRecordedPacket* const recordedPacket = packetStorage(packet, artifactAccess);
    CommandListResourceStateHandoff* const stateSeed = packetStateSeed(packet, artifactAccess);
    const b8 publicationValid = recordedPacket && stateSeed && artifactAccess.exclusiveFor(*this);
    FOUNDATION_FATAL_ASSERT_MSG(publicationValid, "recorded packet rollback requires its exact artifact writer");

    for(usize commandListIndex = 0u; commandListIndex < GpuRecordedPacket::s_MaxCommandLists; ++commandListIndex){
        CommandList* const commandList = recordedPacket->ownedCommandLists[commandListIndex].get();
        if(commandList){
            commandList->revokeGraphRecordingPublication(recordedPacket->commandListRecordingLeaseSerials[commandListIndex]);
        }
    }
    static_assert(noexcept(*recordedPacket = GpuRecordedPacket{}));
    static_assert(noexcept(stateSeed->reset()));
    *recordedPacket = {};
    stateSeed->reset();
}

const GpuRecordedPacket* GpuRecordedGraph::findWithinArtifactOperation(const GpuSubmissionPacketId& packet, const ArtifactOperation& artifactAccess)const noexcept{
    const ArtifactStorage* const storage = m_activeStorage.get();
    if(!artifactAccess.validFor(*this) || !storage || !storage->valid || !packet.valid() || packet.generation != storage->planGeneration || packet.index >= storage->packetCount)
        return nullptr;
    const GpuRecordedPacket& recordedPacket = storage->packets[packet.index];
    return recordedPacket.packet == packet && recordedPacket.commandListCount != 0u ? &recordedPacket : nullptr;
}

GpuTimingRecorder* GpuRecordedGraph::timingRecorderWithinArtifactOperation(const ArtifactOperation& artifactAccess)const noexcept{
    return artifactAccess.validFor(*this) && m_activeStorage && m_activeStorage->valid ? m_activeStorage->timingRecorder : nullptr;
}

u64 GpuRecordedGraph::recordingAttemptGenerationWithinArtifactOperation(const ArtifactOperation& artifactAccess)const noexcept{
    return artifactAccess.validFor(*this) && m_activeStorage && m_activeStorage->valid ? m_activeStorage->recordingAttemptGeneration : 0u;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

