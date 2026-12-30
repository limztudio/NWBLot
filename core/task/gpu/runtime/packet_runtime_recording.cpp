// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "packet_runtime_internal.h"
#include "packet_recording_helpers.h"

#include <core/task/gpu/graph/task_graph.h>
#include <core/graphics/backend_selection/backend.h>
#include <core/task/gpu/capture/command_ir.h>
#include <core/graphics/timing/gpu_timing.h>

#include <global/exception.h>
#include <global/simd/vector.h>
#include <global/simd/vector_arithmetic.h>
#include <global/termination.h>
#include <global/timer.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class GpuNativePacketRecorder::PacketArtifactPublicationScope final : NoCopy{
public:
    PacketArtifactPublicationScope(GpuRecordedGraph& recordedGraph, const GpuSubmissionPacketId packet, const GpuRecordedGraph::ArtifactOperation& artifactAccess)noexcept
        : m_recordedGraph(recordedGraph)
        , m_artifactAccess(artifactAccess)
        , m_packet(packet)
    {}
    ~PacketArtifactPublicationScope()noexcept{
        if(m_active)
            m_recordedGraph.clearPacketPublicationWithoutCallbacks(m_packet, m_artifactAccess);
    }


public:
    void complete()noexcept{ m_active = false; }


private:
    GpuRecordedGraph& m_recordedGraph;
    const GpuRecordedGraph::ArtifactOperation& m_artifactAccess;
    GpuSubmissionPacketId m_packet;
    b8 m_active = true;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class GpuNativePacketRecorder::PacketRecordingExceptionScope final : NoCopy{
public:
    PacketRecordingExceptionScope(
        const GpuTaskGraph& graph,
        const GpuCompiledGraph& compiledGraph,
        const GpuCompiledGraph::ReadView& planAccess,
        const GpuRecordedGraph::ArtifactOperation& artifactAccess,
        const GpuSubmissionPacketId packet,
        const u64 recordingAttemptGeneration,
        GpuRecordedGraph& recordedGraph,
        GpuPacketRecordingLease& recordingLease,
        GpuPacketRecordingAbort* const deferredAbort,
        GpuCommandIrCapture* const commandIrCapture,
        const GpuCommandIrCaptureCheckpoint*& captureCheckpoint,
        CommandListResourceStateHandoff*& packetStateSeed
    )noexcept
        : m_graph(graph)
        , m_compiledGraph(compiledGraph)
        , m_planAccess(planAccess)
        , m_recordedGraph(recordedGraph)
        , m_artifactAccess(artifactAccess)
        , m_recordingLease(recordingLease)
        , m_packetStateSeed(packetStateSeed)
        , m_deferredAbort(deferredAbort)
        , m_commandIrCapture(commandIrCapture)
        , m_packet(packet)
        , m_recordingAttemptGeneration(recordingAttemptGeneration)
        , m_captureCheckpoint(captureCheckpoint)
        , m_uncaughtExceptionCount(UncaughtExceptionCount())
    {}
    ~PacketRecordingExceptionScope()noexcept{
        static_assert(noexcept(static_cast<CommandListResourceStateHandoff*>(nullptr)->reset()));
        static_assert(noexcept(static_cast<GpuCommandIrCapture*>(nullptr)->rollback(GpuCommandIrCaptureCheckpoint{})));

        if(UncaughtExceptionCount() <= m_uncaughtExceptionCount)
            return;
        if(m_packetStateSeed)
            m_packetStateSeed->reset();
        if(m_commandIrCapture && m_captureCheckpoint && !m_commandIrCapture->rollback(*m_captureCheckpoint))
            TerminateInvariant();
        if(m_recordingLease.valid()){
            if(m_deferredAbort){
                const b8 abortDeferred = m_graph.deferPacketRecordingAbort(m_compiledGraph, m_planAccess, m_packet, m_recordingLease, *m_deferredAbort);
                FOUNDATION_FATAL_ASSERT_MSG(abortDeferred, "throwing packet recorder must transfer its exact recording claim");
            }
            else{
                m_recordedGraph.abandonPacketTimingTicketWithoutCallbacks(m_packet, m_artifactAccess);
                const b8 recordingAbandoned = m_graph.abandonPacketRecordingWithoutCallbacks(m_compiledGraph, m_planAccess, m_packet, m_recordingLease);
                FOUNDATION_FATAL_ASSERT_MSG(recordingAbandoned, "throwing packet recorder must abandon its exact recording claim");
            }
        }
        if(m_deferredAbort)
            return;

        const b8 recordingAttemptResolved = m_graph.resolveRecordingAttemptIfTerminal(m_compiledGraph, m_recordingAttemptGeneration);
        FOUNDATION_FATAL_ASSERT_MSG(recordingAttemptResolved, "throwing packet recorder must resolve a terminal recording-plan lease");
    }


private:
    const GpuTaskGraph& m_graph;
    const GpuCompiledGraph& m_compiledGraph;
    const GpuCompiledGraph::ReadView& m_planAccess;
    GpuRecordedGraph& m_recordedGraph;
    const GpuRecordedGraph::ArtifactOperation& m_artifactAccess;
    GpuPacketRecordingLease& m_recordingLease;
    CommandListResourceStateHandoff*& m_packetStateSeed;
    GpuPacketRecordingAbort* m_deferredAbort = nullptr;
    GpuCommandIrCapture* m_commandIrCapture = nullptr;
    GpuSubmissionPacketId m_packet;
    u64 m_recordingAttemptGeneration = 0u;
    const GpuCommandIrCaptureCheckpoint*& m_captureCheckpoint;
    i32 m_uncaughtExceptionCount = 0;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 GpuNativePacketRecorder::recordPacket(
    const GpuTaskGraph& graph,
    const GpuTaskGraph::DeclarationReadView& declarationAccess,
    const GpuCompiledGraph& compiledGraph,
    const GpuCompiledGraph::ReadView& planAccess,
    const GpuRecordedGraph::ArtifactOperation& artifactAccess,
    const GpuSubmissionPacketId packetID,
    const u64 recordingWorkerDomain,
    const u32 recordingWorkerIndex,
    const PreclaimedPacketRecording* const preclaimed,
    Alloc::ScratchArena& stateFanInScratchArena,
    GpuRecordedGraph::PacketRecordingScratch& scratch,
    GpuRecordedGraph& outRecordedGraph,
    GpuCommandIrCapture* const commandIrCapture,
    GpuPacketRecordingAbort* const deferredAbort
)const{
    if(deferredAbort && deferredAbort->valid()){
        FOUNDATION_ASSERT_MSG(false, FOUNDATION_TEXT("Packet recording abort output must be fresh"));
        return false;
    }
    if(!declarationAccess.validFor(graph) || !planAccess.validFor(compiledGraph) || !artifactAccess.exclusiveFor(outRecordedGraph))
        return false;

    const u64 recordingAttemptGeneration = outRecordedGraph.recordingAttemptGenerationWithinArtifactOperation(artifactAccess);
    if(
        m_device.getDeviceGeneration() != planAccess.deviceGeneration()
        || !outRecordedGraph.validForWithinArtifactOperation(graph, declarationAccess, compiledGraph, planAccess, artifactAccess)
    )
        return false;
    if(commandIrCapture && commandIrCapture->recordCount() != 0u && (commandIrCapture->graphGeneration() != planAccess.generation() || commandIrCapture->planGeneration() != planAccess.planGeneration()))
        return false;
    if(commandIrCapture && commandIrCapture->recordCount() != 0u && commandIrCapture->recordingAttemptGeneration() != recordingAttemptGeneration)
        return false;
    if(outRecordedGraph.findWithinArtifactOperation(packetID, artifactAccess))
        return false;

    const GpuCompiledPacketView packetView = planAccess.packet(packetID);
    if(!packetView.valid())
        return false;
    const GpuSubmissionPacket& packet = *packetView.plan;
    const GpuTaskId* const tasks = packetView.tasks;
    const GpuPhysicalQueueInfo* const queue = planAccess.queueInfo(packet.queue);
    GpuTimingSubmissionTicket* const packetTimingTicket = outRecordedGraph.packetTimingTicket(packetID, artifactAccess);
    if(
        packet.taskCount == 0u
        || !queue
        || queue->queueClass >= CommandQueue::kCount
        || !m_device.matchesPhysicalQueueIdentity(packet.queue)
        || packet.recordsTiming != static_cast<b8>(packetTimingTicket)
        || (packetTimingTicket && (!m_timingRecorder || outRecordedGraph.timingRecorderWithinArtifactOperation(artifactAccess) != m_timingRecorder))
    )
        return false;
    const CommandListResourceStateHandoff* initialStates = nullptr;
    CommandListResourceStateHandoff* packetStateSeed = nullptr;
    GpuCommandIrCaptureCheckpoint captureCheckpoint;
    const GpuCommandIrCaptureCheckpoint* capturedPrefix = nullptr;
    GpuPacketRecordingLease localRecordingLease;
    GpuPacketRecordingAccess localRecordingAccess;
    GpuPacketRecordingLease& recordingLease = preclaimed && preclaimed->lease ? *preclaimed->lease : localRecordingLease;
    const GpuPacketRecordingAccess& recordingAccess = preclaimed && preclaimed->access ? *preclaimed->access : localRecordingAccess;
    const auto abortPacketRecording = [&]{
        if(deferredAbort){
            const b8 abortDeferred = graph.deferPacketRecordingAbort(compiledGraph, planAccess, packetID, recordingLease, *deferredAbort);
            FOUNDATION_FATAL_ASSERT_MSG(abortDeferred, "failed to transfer an active packet recording abort");
            return;
        }
        outRecordedGraph.discardPacketTimingTicket(packetID, artifactAccess);
        graph.abortPacketRecording(compiledGraph, planAccess, packetID, recordingLease);
    };
    if(!preclaimed || !preclaimed->lease || !preclaimed->access){
        if(!graph.beginPacketRecording(compiledGraph, planAccess, packetID, recordingAttemptGeneration, localRecordingLease, &localRecordingAccess))
            return false;
    }
    if(!recordingAccess.validFor(graph, compiledGraph, planAccess, packetID)){
        abortPacketRecording();
        return false;
    }
    const b8 collectDetailedTimings = m_timingRecorder && m_timingRecorder->collectionActiveFast();
    PacketRecordingExceptionScope exceptionScope(graph, compiledGraph, planAccess, artifactAccess, packetID, recordingAttemptGeneration, outRecordedGraph, recordingLease, deferredAbort, commandIrCapture, capturedPrefix, packetStateSeed);
    const Timer recordingBegin = collectDetailedTimings ? TimerNow() : Timer{};

    if(packet.externalDependencyCount != 0u){
        CpuTaskScheduler& cpuScheduler = m_device.getCpuScheduler();
        for(u32 depIdx = 0u; depIdx < packet.externalDependencyCount; ++depIdx){
            const GpuExternalCompletionId dependency = packetView.externalDependencies[depIdx];
            if(!declarationAccess.validExternalCompletion(dependency)){
                abortPacketRecording();
                return false;
            }
            const GpuTaskGraphExternalCompletionView extView = declarationAccess.externalCompletionAt(dependency.index);
            if(extView.kind != GpuExternalCompletionKind::CpuTask || extView.cpuDependencyStage != GpuCpuDependencyStage::Record)
                continue;
            if(!extView.cpuTask.valid() || extView.cpuTask.domainIdentity != cpuScheduler.domainIdentity()){
                abortPacketRecording();
                return false;
            }
            const CpuTaskStatus::Enum status = cpuScheduler.queryStatus(extView.cpuTask);
            if(status == CpuTaskStatus::Invalid || status == CpuTaskStatus::Canceled){
                abortPacketRecording();
                return false;
            }
            if(status == CpuTaskStatus::Pending)
                cpuScheduler.wait(extView.cpuTask);
            if(cpuScheduler.queryStatus(extView.cpuTask) != CpuTaskStatus::Completed){
                abortPacketRecording();
                return false;
            }
        }
    }

    const auto initialStateResult = outRecordedGraph.buildPacketInitialStateSeed(scratch, stateFanInScratchArena, m_device, m_persistentStateTracker, graph, declarationAccess, compiledGraph, planAccess, artifactAccess, packetID);
    if(!initialStateResult){
        abortPacketRecording();
        return false;
    }
    initialStates = *initialStateResult;

    packetStateSeed = outRecordedGraph.packetStateSeed(packetID, artifactAccess);
    if(!packetStateSeed){
        abortPacketRecording();
        return false;
    }
    packetStateSeed->reset();

    if(!preflightPacketResources(graph, declarationAccess, compiledGraph, planAccess, recordingAccess, packetID, initialStates, stateFanInScratchArena, scratch)){
        packetStateSeed->reset();
        abortPacketRecording();
        return false;
    }

    if(commandIrCapture && !commandIrCapture->beginRecordingAttempt(recordingAttemptGeneration)){
        packetStateSeed->reset();
        abortPacketRecording();
        return false;
    }
    if(commandIrCapture){
        captureCheckpoint = commandIrCapture->checkpoint();
        capturedPrefix = &captureCheckpoint;
    }

    CommandListParameters parameters;
    parameters.setQueueType(queue->queueClass).setPhysicalQueue(packet.queue);
    parameters.setRecordingWorker(recordingWorkerDomain, recordingWorkerIndex);
    const Timer commandListAcquisitionBegin = collectDetailedTimings ? TimerNow() : Timer{};
    auto commandListResult = scratch.acquireCommandList(m_device, parameters);
    if(!commandListResult){
        packetStateSeed->reset();
        abortPacketRecording();
        if(commandIrCapture && !commandIrCapture->rollback(captureCheckpoint))
            TerminateInvariant();
        return false;
    }
    CommandListHandle commandList = Move(*commandListResult);

    commandList->open(initialStates);
    const f64 commandListAcquisitionSeconds = collectDetailedTimings ? DurationInSeconds<f64>(TimerNow(), commandListAcquisitionBegin) : 0.0;
    const u64 packetRecordingLeaseSerial = commandList->recordingLeaseSerial();
    CommandList::GraphRecordingOwnership graphRecordingOwnership(*commandList, packetRecordingLeaseSerial);
    b8 recorded = commandList->hasCommandBuffer() && !commandList->commandRecordingFailed();
    b8 packetRecordingLeaseIntact = commandList->matchesRecordingLease(packetRecordingLeaseSerial);
    Optional<GpuTimingSubmissionTicket::RecordingScope> packetTimingRecordingScope;
    Optional<GpuTimingMeasure> packetTiming;
    CommandMarkerRecordingToken packetMarker;
    if(recorded && packetTimingTicket){
        packetTimingRecordingScope.emplace(*packetTimingTicket);
        const auto packetScopeName = GpuPacketRecordingDetail::PacketTimingScopeName(declarationAccess, planAccess, packetID);
        if(packetScopeName)
            packetTiming.emplace(*m_timingRecorder, GpuPacketRecordingDetail::TimingScopeDefinition(*packetScopeName, GpuPacketRecordingDetail::s_PacketMarkerLabel), m_device, *commandList);
        else
            recorded = false;
    }
    else if(recorded){
        packetMarker = commandList->beginMarkerLease(GpuPacketRecordingDetail::s_PacketMarkerLabel);
    }
    packetRecordingLeaseIntact = commandList->matchesRecordingLease(packetRecordingLeaseSerial);
    if(recorded && (!packetRecordingLeaseIntact || commandList->commandRecordingFailed()))
        recorded = false;
    u32 barrierCount = 0u;
    f64 graphBarrierRecordingSeconds = 0.0;
    f64 taskRecordSeconds = 0.0;
    const u8 packetFlags = planAccess.packetRuntimeFlags(packetID.index);
    const b8 hasRetainedInitialStateResource = (packetFlags & GpuCompiledGraph::PacketRuntimeFlag::HasRetainedInitialStateResource) != 0u;
    for(u32 taskIndex = 0u; recorded && taskIndex < packet.taskCount; ++taskIndex){
        const GpuTaskId task = tasks[taskIndex];
        const GpuTaskGraphTaskView taskView = declarationAccess.taskAt(task.index);
        const GpuCompiledTaskView compiledTaskView = planAccess.findTask(task);
        const GpuCompiledTask* const compiledTask = compiledTaskView.plan;
        FOUNDATION_ASSERT(compiledTaskView.valid() && compiledTask->packet == packetID);
        if(compiledTask->timingPolicy != taskView.timing.policy){
            recorded = false;
            break;
        }
        const GpuTaskRecordContext context{
            .declarations = declarationAccess,
            .compiledPlan = planAccess,
            .recordingAttemptGeneration = recordingAttemptGeneration,
            .task = task,
            .packet = packetID,
            .queue = packet.queue,
            .commandIrCapture = commandIrCapture,
        };
        const GpuCompiledBarrier* const prologueBarriers = compiledTaskView.prologueBarriers;
        barrierCount += compiledTask->prologueBarrierCount;
        if(recorded && (compiledTask->prologueBarrierCount != 0u || hasRetainedInitialStateResource)){
            commandList->setTaskBarrierCapabilities(taskView.commands.allowedCapabilities());
            const Timer graphPrologueRecordingBegin = collectDetailedTimings ? TimerNow() : Timer{};
            CommandList::BarrierBatchScope prologueBarrierBatch(*commandList);
            if(compiledTask->prologueBarrierCount != 0u){
                b8 hasUnknownInitialBarrier = false;
                for(u32 barrierIndex = 0u; barrierIndex < compiledTask->prologueBarrierCount; ++barrierIndex){
                    if(prologueBarriers[barrierIndex].isGraphInitialState && prologueBarriers[barrierIndex].before == ResourceStates::Unknown){
                        hasUnknownInitialBarrier = true;
                        break;
                    }
                }
                if(!hasUnknownInitialBarrier){
                    recorded = graph.applyCompiledBarriers(compiledGraph, planAccess, recordingAccess, task, Span<const GpuCompiledBarrier>(prologueBarriers, compiledTask->prologueBarrierCount), *commandList);
                }
                else if(!recordingAccess.validForTask(graph, compiledGraph, planAccess, task)){
                    recorded = false;
                }
                else{
                    for(u32 barrierIndex = 0u; recorded && barrierIndex < compiledTask->prologueBarrierCount; ++barrierIndex){
                        const GpuCompiledBarrier& barrier = prologueBarriers[barrierIndex];
                        if(barrier.isGraphInitialState && barrier.before == ResourceStates::Unknown){
                            if(!GpuPacketRecordingDetail::HasExplicitKnownInitialState(declarationAccess, barrier, *commandList)){
                                const GpuTaskGraphResourceView resource = declarationAccess.resourceAt(barrier.resource.index);
                                NWB_LOGGER_ERROR(FOUNDATION_TEXT("Gpu task graph: rejecting task '{}' because first-read resource '{}' has no explicit initial native state source"), ConvertString(taskView.markerLabel), ConvertString(resource.markerLabel));
                                recorded = false;
                                break;
                            }

                            GpuCompiledBarrier loweredBarrier = barrier;
                            loweredBarrier.isGraphInitialState = false;
                            recorded = graph.applyCompiledBarrierValidated(planAccess, loweredBarrier, *commandList);
                        }
                        else
                            recorded = graph.applyCompiledBarrierValidated(planAccess, barrier, *commandList);
                    }
                }
            }
            if(recorded && hasRetainedInitialStateResource)
                recorded = graph.seedTaskRetainedResourceStates(compiledGraph, planAccess, recordingAccess, task, *commandList);
            if(recorded)
                commandList->commitBarriers();
            if(collectDetailedTimings)
                graphBarrierRecordingSeconds = VectorDoubleGetX(VectorDoubleAdd(VectorDoubleReplicate(graphBarrierRecordingSeconds), VectorDoubleReplicate(DurationInSeconds<f64>(TimerNow(), graphPrologueRecordingBegin))));
        }
        const u64 taskRecordingLeaseSerial = commandList->recordingLeaseSerial();
        b8 taskRecordingLeaseIntact = commandList->matchesRecordingLease(taskRecordingLeaseSerial);
        if(recorded && (!taskRecordingLeaseIntact || commandList->commandRecordingFailed())){
            NWB_LOGGER_CRITICAL_WARNING(FOUNDATION_TEXT("Gpu task graph: rejecting task '{}' because its prologue invalidated or replaced the native command buffer"), ConvertString(taskView.markerLabel));
            recorded = false;
        }
        Optional<GpuTimingMeasure> taskTiming;
        CommandMarkerRecordingToken taskMarker;
        if(recorded){
            if(compiledTask->timingPolicy == GpuTaskTimingPolicy::Task){
                taskTiming.emplace(*m_timingRecorder, GpuPacketRecordingDetail::TimingScopeDefinition(taskView.identity, taskView.markerLabel.empty() ? GpuPacketRecordingDetail::s_DefaultTaskMarkerLabel : taskView.markerLabel), m_device, *commandList);
            }
            else{
                taskMarker = commandList->beginMarkerLease(taskView.markerLabel);
            }
            taskRecordingLeaseIntact = commandList->matchesRecordingLease(taskRecordingLeaseSerial);
            if(!taskRecordingLeaseIntact || commandList->commandRecordingFailed()){
                NWB_LOGGER_CRITICAL_WARNING(FOUNDATION_TEXT("Gpu task graph: rejecting task '{}' because its marker invalidated or replaced the native command buffer"), ConvertString(taskView.markerLabel));
                recorded = false;
            }
        }
#if defined(NWB_DEBUG)
        b8 taskCapabilityTrackingStarted = false;
        if(recorded){
            commandList->beginTaskCapabilityTracking(taskView.commands.allowedCapabilities());
            taskCapabilityTrackingStarted = true;
        }
#endif
        if(recorded){
            commandList->setTaskBarrierCapabilities(taskView.commands.allowedCapabilities());
            const Timer taskRecordBegin = collectDetailedTimings ? TimerNow() : Timer{};
            const auto taskRecorded = graph.recordTask(task, context, recordingLease, *commandList);
            recorded = static_cast<b8>(taskRecorded);
            const b8 recordThunkInvoked = !taskRecorded && taskRecorded.error().recordThunkInvoked;
            if(collectDetailedTimings)
                taskRecordSeconds = VectorDoubleGetX(VectorDoubleAdd(VectorDoubleReplicate(taskRecordSeconds), VectorDoubleReplicate(DurationInSeconds<f64>(TimerNow(), taskRecordBegin))));
            taskRecordingLeaseIntact = commandList->matchesRecordingLease(taskRecordingLeaseSerial);
            if(!taskRecordingLeaseIntact){
                NWB_LOGGER_CRITICAL_WARNING(FOUNDATION_TEXT("Gpu task graph: rejecting task '{}' because its record thunk closed or replaced the native command buffer"), ConvertString(taskView.markerLabel));
                recorded = false;
            }
            else if(commandList->commandRecordingFailed()){
                NWB_LOGGER_CRITICAL_WARNING(FOUNDATION_TEXT("Gpu task graph: rejecting task '{}' because native command recording failed on exact queue {}:{}"), ConvertString(taskView.markerLabel), packet.queue.index, packet.queue.deviceGeneration);
                recorded = false;
            }
            else if(!recorded && recordThunkInvoked){
                NWB_LOGGER_CRITICAL_WARNING(FOUNDATION_TEXT("Gpu task graph: semantic record thunk for task identity '{}' marker '{}' returned false for packet {}:{} on assigned physical queue class {} index {} device generation {}")
                    , ConvertString(taskView.identity.resolvedText())
                    , ConvertString(taskView.markerLabel)
                    , packetID.index
                    , packetID.generation
                    , static_cast<u32>(queue->queueClass)
                    , queue->id.index
                    , queue->id.deviceGeneration
                );
            }
        }
        if(recorded)
            commandList->endRenderPass();
        taskRecordingLeaseIntact = commandList->matchesRecordingLease(taskRecordingLeaseSerial);
        if(recorded && (!taskRecordingLeaseIntact || commandList->commandRecordingFailed()))
            recorded = false;
#if defined(NWB_DEBUG)
        GpuQueueCapability::Mask usedCapabilities = GpuQueueCapability::None;
        if(taskCapabilityTrackingStarted){
            if(taskRecordingLeaseIntact)
                usedCapabilities = commandList->endTaskCapabilityTracking();
            else
                commandList->cancelTaskCapabilityTracking();
        }
        if(recorded && (!GpuPacketRecordingDetail::HasQueueCapabilities(taskView.commands.allowedCapabilities(), usedCapabilities) || !GpuPacketRecordingDetail::HasQueueCapabilities(queue->capabilities, usedCapabilities))){
            NWB_LOGGER_CRITICAL_WARNING(FOUNDATION_TEXT("Gpu task graph: rejecting task '{}' because capability mask {} is outside declared mask {} on assigned queue {}:{} (mask {})")
                , ConvertString(taskView.markerLabel)
                , static_cast<u32>(usedCapabilities)
                , static_cast<u32>(taskView.commands.allowedCapabilities())
                , static_cast<u32>(queue->queueClass)
                , queue->id.index
                , static_cast<u32>(queue->capabilities)
            );
            recorded = false;
        }
#endif
        if(taskTiming.has_value()){
            if(taskRecordingLeaseIntact){
                if(recorded){
                    taskTiming.value().finishTiming(*commandList);
                    if(!taskTiming.value().finishMarker())
                        recorded = false;
                }
                else{
                    taskTiming.value().discardTiming();
                    taskTiming.value().abandonMarker();
                }
            }
            else{
                taskTiming.value().discardTiming();
                taskTiming.value().abandonMarker();
            }
            taskTiming.reset();
        }
        else if(taskMarker.valid()){
            if(recorded && taskRecordingLeaseIntact)
                recorded = commandList->endMarkerLease(taskMarker);
            else
                commandList->abandonMarkerLease(taskMarker);
        }
        if(recorded){
            commandList->resetTaskBarrierCapabilities();
            const Span<const GpuCompiledBarrier> epilogueSpan(compiledTaskView.epilogueBarriers, compiledTask->epilogueBarrierCount);
            const Timer graphEpilogueRecordingBegin = collectDetailedTimings ? TimerNow() : Timer{};
            {
                CommandList::BarrierBatchScope epilogueBarrierBatch(*commandList);
                recorded = graph.reconcileTaskExitResourceStates(compiledGraph, planAccess, recordingAccess, task, epilogueSpan, *commandList);
                if(recorded && compiledTask->epilogueBarrierCount != 0u){
                    recorded = graph.applyCompiledBarriers(compiledGraph, planAccess, recordingAccess, task, epilogueSpan, *commandList);
                    barrierCount += compiledTask->epilogueBarrierCount;
                }
            }
            if(recorded)
                commandList->commitBarriers();
            if(collectDetailedTimings && compiledTask->epilogueBarrierCount != 0u)
                graphBarrierRecordingSeconds = VectorDoubleGetX(VectorDoubleAdd(VectorDoubleReplicate(graphBarrierRecordingSeconds), VectorDoubleReplicate(DurationInSeconds<f64>(TimerNow(), graphEpilogueRecordingBegin))));
        }
    }
    commandList->resetTaskBarrierCapabilities();
    packetRecordingLeaseIntact = commandList->matchesRecordingLease(packetRecordingLeaseSerial);
    if(recorded && (!packetRecordingLeaseIntact || commandList->commandRecordingFailed()))
        recorded = false;
    if(packetTiming.has_value()){
        if(packetRecordingLeaseIntact){
            if(recorded){
                packetTiming.value().finishTiming(*commandList);
                if(!packetTiming.value().finishMarker())
                    recorded = false;
            }
            else{
                packetTiming.value().discardTiming();
                packetTiming.value().abandonMarker();
            }
        }
        else{
            packetTiming.value().discardTiming();
            packetTiming.value().abandonMarker();
        }
        packetTiming.reset();
    }
    else if(packetMarker.valid()){
        if(recorded && packetRecordingLeaseIntact)
            recorded = commandList->endMarkerLease(packetMarker);
        else
            commandList->abandonMarkerLease(packetMarker);
    }
    packetTimingRecordingScope.reset();
    if(recorded && commandList->commandRecordingFailed())
        recorded = false;
    const b8 needsStateExport =
        (planAccess.packetRuntimeFlags(packetID.index) & (GpuCompiledGraph::PacketRuntimeFlag::HasBackendResourceUse | GpuCompiledGraph::PacketRuntimeFlag::HasExportedStateConsumer)) != 0u
        || commandList->hasPendingOwnershipReleases()
    ;
    recorded = graphRecordingOwnership.finish(recorded, needsStateExport ? packetStateSeed : nullptr);
    if(!recorded){
        packetStateSeed->reset();
        abortPacketRecording();
        if(commandIrCapture && !commandIrCapture->rollback(captureCheckpoint))
            TerminateInvariant();
        return false;
    }
    const Timer recordingEnd = collectDetailedTimings ? TimerNow() : Timer{};
    GpuRecordedPacket* const recordedPacketStorage = outRecordedGraph.packetStorage(packetID, artifactAccess);
    FOUNDATION_FATAL_ASSERT_MSG(recordedPacketStorage, "recorded packet publication requires exact artifact storage");
    GpuRecordedPacket& recordedPacket = *recordedPacketStorage;
    recordedPacket.packet = packetID;
    recordedPacket.commandLists[0u] = commandList.get();
    recordedPacket.commandListRecordingLeaseSerials[0u] = packetRecordingLeaseSerial;
    recordedPacket.ownedCommandLists[0u] = Move(commandList);
    recordedPacket.taskCount = packet.taskCount;
    recordedPacket.barrierCount = barrierCount;
    recordedPacket.commandListAcquisitionSeconds = commandListAcquisitionSeconds;
    recordedPacket.graphBarrierRecordingSeconds = graphBarrierRecordingSeconds;
    recordedPacket.taskRecordSeconds = taskRecordSeconds;
    recordedPacket.recordingBeginNanoseconds = collectDetailedTimings ? DurationInNS<u64>(recordingBegin) : 0u;
    recordedPacket.recordingEndNanoseconds = collectDetailedTimings ? DurationInNS<u64>(recordingEnd) : 0u;
    recordedPacket.recordingSeconds = collectDetailedTimings ? DurationInSeconds<f64>(recordingEnd, recordingBegin) : 0.0;
    recordedPacket.recordingWorkerDomain = recordingWorkerDomain;
    recordedPacket.recordingWorkerIndex = recordingWorkerIndex;
    graphRecordingOwnership.publish();
    recordedPacket.commandListCount = 1u;
    if(preclaimed && preclaimed->deferComplete)
        return true;
    PacketArtifactPublicationScope artifactPublication(outRecordedGraph, packetID, artifactAccess);
    const b8 packetRecordingCompleted = graph.completePacketRecording(compiledGraph, planAccess, packetID, recordingLease);
    FOUNDATION_FATAL_ASSERT_MSG(packetRecordingCompleted, "recorded artifact publication must retain its exact graph packet claim");
    artifactPublication.complete();
    return true;
}

b8 GpuNativePacketRecorder::prepareRecordingAttempt(
    const GpuTaskGraph& graph,
    const GpuCompiledGraph& compiledGraph,
    const GpuSubmissionPacketRange& range,
    const GpuTaskGraph::DeclarationReadView& declarationAccess,
    const GpuCompiledGraph::ReadView& planAccess,
    const GpuRecordedGraph::ArtifactOperation& artifactAccess,
    Alloc::ScratchArena& scratchArena,
    GpuRecordedGraph& outRecordedGraph
)const{
    if(!range.valid() || !planAccess.validFor(compiledGraph) || !artifactAccess.exclusiveFor(outRecordedGraph) || !planAccess.validFor(declarationAccess) || m_device.getDeviceGeneration() != planAccess.deviceGeneration() || !planAccess.validPacketRange(range))
        return false;
    if(!GpuPacketRecordingDetail::PrepareCompiledTimingQueries(declarationAccess, planAccess, scratchArena, m_timingRecorder))
        return false;
    const b8 artifactMatchesPlan = outRecordedGraph.validForWithinArtifactOperation(graph, declarationAccess, compiledGraph, planAccess, artifactAccess);
    if(artifactMatchesPlan && graph.matchesRecordingAttempt(compiledGraph, outRecordedGraph.recordingAttemptGenerationWithinArtifactOperation(artifactAccess))){
        GpuTimingRecorder* const artifactTimingRecorder = outRecordedGraph.timingRecorderWithinArtifactOperation(artifactAccess);
        return !artifactTimingRecorder || artifactTimingRecorder == m_timingRecorder;
    }
    if(!outRecordedGraph.prepareRecordingStorageCandidate(compiledGraph, planAccess, m_timingRecorder))
        return false;

    GpuRecordingAttemptScope provisionalAttempt;
    if(!graph.beginRecordingAttemptRange(compiledGraph, range, declarationAccess, planAccess, provisionalAttempt))
        return false;

    if(!outRecordedGraph.validForWithinArtifactOperation(graph, declarationAccess, compiledGraph, planAccess, artifactAccess) && !provisionalAttempt.m_graph)
        return false;
    if(!provisionalAttempt.m_graph)
        return true;

    outRecordedGraph.publishStorageCandidate(&graph, compiledGraph, planAccess, provisionalAttempt.m_recordingAttemptGeneration, artifactAccess);
    provisionalAttempt.complete();
    return outRecordedGraph.validForWithinArtifactOperation(graph, declarationAccess, compiledGraph, planAccess, artifactAccess);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

