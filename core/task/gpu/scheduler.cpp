// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "scheduler.h"

#include <core/task/gpu/runtime/packet_runtime_internal.h>
#include "scheduler_submission_bindings.h"
#include <core/task/gpu/graph/task_graph.h>

#include <core/common/log.h>
#include <core/graphics/backend_selection/backend.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_gpu_task_scheduler{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] Expected<GpuSubmissionPacketRange, GpuSubmissionPacketId> FindNormalGraphPacketRange(const GpuCompiledGraph::ReadView& planAccess, const GpuTaskId& terminalTask)noexcept{
    const usize packetCount = planAccess.packetCount();
    if(packetCount == 0u)
        return MakeUnexpected(GpuSubmissionPacketId{});

    if(terminalTask.valid()){
        const GpuSubmissionPacketId terminalPacket = planAccess.packetForTask(terminalTask);
        if(!terminalPacket.valid())
            return MakeUnexpected(GpuSubmissionPacketId{});
        for(usize packetIndex = 0u; packetIndex <= terminalPacket.index; ++packetIndex){
            const GpuSubmissionPacketId packet = planAccess.packetIdAt(packetIndex);
            const GpuCompiledPacketView packetView = planAccess.packet(packet);
            if(!packetView.valid())
                return MakeUnexpected(GpuSubmissionPacketId{});
            if(!packetView.plan->joinsAcceptedQueueFrontier)
                continue;
            return MakeUnexpected(packet);
        }

        const GpuSubmissionPacketRange range = planAccess.packetRange(planAccess.packetIdAt(0u), terminalPacket);
        if(!planAccess.validPacketRange(range))
            return MakeUnexpected(GpuSubmissionPacketId{});
        return range;
    }

    usize firstFrontierPacketIndex = packetCount;
    for(usize packetIndex = 0u; packetIndex < packetCount; ++packetIndex){
        const GpuSubmissionPacketId packet = planAccess.packetIdAt(packetIndex);
        const GpuCompiledPacketView packetView = planAccess.packet(packet);
        if(!packetView.valid())
            return MakeUnexpected(GpuSubmissionPacketId{});
        if(packetView.plan->joinsAcceptedQueueFrontier){
            if(firstFrontierPacketIndex == packetCount)
                firstFrontierPacketIndex = packetIndex;
            continue;
        }
        if(firstFrontierPacketIndex != packetCount){
            return MakeUnexpected(packet);
        }
    }

    if(firstFrontierPacketIndex == 0u){
        return MakeUnexpected(planAccess.packetIdAt(0u));
    }

    const GpuSubmissionPacketId firstPacket = planAccess.packetIdAt(0u);
    const GpuSubmissionPacketId lastPacket = planAccess.packetIdAt(firstFrontierPacketIndex == packetCount ? packetCount - 1u : firstFrontierPacketIndex - 1u);
    const GpuSubmissionPacketRange range = planAccess.packetRange(firstPacket, lastPacket);
    if(!planAccess.validPacketRange(range))
        return MakeUnexpected(GpuSubmissionPacketId{});
    return range;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 GpuTaskScheduler::submitGraphWithinDeviceOperation(
    const GpuCompiledGraph& compiledGraph,
    const GpuNativePacketRecorder& recorder,
    const GpuTaskGraphNormalExecutionDesc& desc,
    Alloc::ScratchArena& scratchArena,
    GpuTaskGraph& graph,
    GpuRecordedGraph& recordedGraph,
    GpuGraphSubmissionTransaction& transaction,
    GpuSubmissionPacketId* const outFailedPacket
)const{
    if(outFailedPacket)
        *outFailedPacket = {};
    if(&recorder.m_device != &device())
        return false;

    GpuTaskSubmissionDetail::TaskCompletionBindings completionBindings(scratchArena);
    Vector<GpuTaskGraphTaskCompletionBinding, Alloc::ScratchArena> mergedCompletionBindings(scratchArena);
    if(desc.taskCompletionBindingCount != 0u && !desc.taskCompletionBindings)
        return false;
    if(desc.taskCompletionBindingCount != 0u && desc.taskCompletionBindings){
        mergedCompletionBindings.assign(
            desc.taskCompletionBindings,
            desc.taskCompletionBindings + desc.taskCompletionBindingCount
        );
    }

    struct UnattachedCompletionBindingsGuard final : NoCopy{
        CpuTaskScheduler& cpuScheduler;
        Vector<GpuTaskGraphTaskCompletionBinding, Alloc::ScratchArena>& rawBindings;
        GpuTaskSubmissionDetail::TaskCompletionBindings* resolvedBindings = nullptr;

        UnattachedCompletionBindingsGuard(CpuTaskScheduler& inScheduler, Vector<GpuTaskGraphTaskCompletionBinding, Alloc::ScratchArena>& inRawBindings)noexcept
            : cpuScheduler(inScheduler)
            , rawBindings(inRawBindings)
        {}
        ~UnattachedCompletionBindingsGuard()noexcept{
            if(resolvedBindings){
                resolvedBindings->cancelUnattached(cpuScheduler);
                return;
            }
            const u64 domainIdentity = cpuScheduler.domainIdentity();
            for(const GpuTaskGraphTaskCompletionBinding& binding : rawBindings){
                if(binding.completionTask.valid() && binding.completionTask.domainIdentity == domainIdentity){
                    if(!cpuScheduler.completeExternalTask(binding.completionTask, true))
                        NWB_LOGGER_WARNING(FOUNDATION_TEXT("GpuTaskScheduler: Failed to cancel unattached completion binding"));
                }
            }
        }
    };
    UnattachedCompletionBindingsGuard completionGuard(
        device().getCpuScheduler(),
        mergedCompletionBindings
    );

    CompositeSubmissionOperationScope compositeScope(graph, transaction, compiledGraph, recordedGraph, outFailedPacket);
    if(!compositeScope.valid())
        return false;
    const GpuCompiledGraph::ReadView& planAccess = compositeScope.planAccess();
    const GpuRecordedGraph::ArtifactOperation& artifactOperation = compositeScope.artifactOperation();

    GpuTaskGraph::DeclarationReadView declarationAccess = GpuTaskGraph::DeclarationReadView::TryAcquire(graph);
    GpuSubmissionPacketRange normalRange;
    GpuSubmissionPacketId failedPacket;
    if(!planAccess.validFor(declarationAccess) || !transaction.validFor(planAccess))
        return false;
    {
        const auto range = __hidden_gpu_task_scheduler::FindNormalGraphPacketRange(planAccess, desc.terminalTask);
        if(!range){
            if(outFailedPacket)
                *outFailedPacket = range.error();
            return false;
        }
        normalRange = *range;
        compositeScope.setFailedPacket(normalRange.first);
        graph.takeTaskCompletionBindingsForPacketRange(planAccess, normalRange, mergedCompletionBindings, device().getCpuScheduler());
        const Span<const GpuTaskGraphTaskCompletionBinding> completionBindingsSpan(
            mergedCompletionBindings.data(),
            mergedCompletionBindings.size()
        );
        if(
            (desc.taskTimingTicketCount != 0u && !desc.taskTimingTickets)
            || (desc.taskAcceptedCallbackCount != 0u && !desc.taskAcceptedCallbacks)
            || (desc.taskSubmissionHookCount != 0u && !desc.taskSubmissionHooks)
            || !completionBindings.resolve(
                declarationAccess,
                planAccess,
                normalRange,
                device().getCpuScheduler().domainIdentity(),
                completionBindingsSpan
            )
        )
            return false;
        completionGuard.resolvedBindings = &completionBindings;

        if(!prepareRecordingAttemptAndBindTransactionWithinSubmissionOperation(compiledGraph, normalRange.first, artifactOperation, declarationAccess, planAccess, recorder.m_timingRecorder, graph, recordedGraph, transaction))
            return false;
    }

    if(!recordPacketRange(graph, declarationAccess, compiledGraph, planAccess, artifactOperation, recorder, normalRange, desc.readyFrontierScheduler, scratchArena, recordedGraph, desc.commandIrCapture, &failedPacket)){
        if(outFailedPacket)
            *outFailedPacket = failedPacket;
        return false;
    }

    if(!submitPacketRangeWithinSubmissionOperation(
        declarationAccess,
        compiledGraph,
        planAccess,
        recordedGraph,
        artifactOperation,
        normalRange,
        Span<const GpuTaskGraphTaskTimingTicket>(desc.taskTimingTickets, desc.taskTimingTicketCount),
        Span<const GpuTaskGraphTaskAcceptedCallback>(desc.taskAcceptedCallbacks, desc.taskAcceptedCallbackCount),
        Span<const GpuTaskGraphTaskSubmissionHook>(desc.taskSubmissionHooks, desc.taskSubmissionHookCount),
        &completionBindings,
        scratchArena,
        graph,
        transaction,
        &failedPacket
    )){
        if(outFailedPacket)
            *outFailedPacket = failedPacket;
        return false;
    }
    return true;
}


b8 GpuTaskScheduler::recordAndSubmitAcceptedFrontierTask(
    const GpuCompiledGraph& compiledGraph,
    const GpuNativePacketRecorder& recorder,
    const GpuTaskId task,
    Alloc::ScratchArena& scratchArena,
    GpuTaskGraph& graph,
    GpuRecordedGraph& recordedGraph,
    GpuGraphSubmissionTransaction& transaction,
    GpuSubmissionPacketId* const outFailedPacket
)const{
    if(outFailedPacket)
        *outFailedPacket = {};
    DeviceOperation deviceOperation(*this);
    if(!deviceOperation.m_admitted || &recorder.m_device != &device())
        return false;

    CompositeSubmissionOperationScope compositeScope(graph, transaction, compiledGraph, recordedGraph, outFailedPacket);
    if(!compositeScope.valid())
        return false;
    const GpuCompiledGraph::ReadView& planAccess = compositeScope.planAccess();
    const GpuRecordedGraph::ArtifactOperation& artifactOperation = compositeScope.artifactOperation();

    const auto rejectTask = [&](const GpuTaskGraph::DeclarationReadView& declarationAccess){
        if(planAccess.validFor(declarationAccess) && transaction.validFor(planAccess) && planAccess.findTask(task).valid()){
            u64 recordingAttemptGeneration = recordedGraph.recordingAttemptGeneration();
            if(recordingAttemptGeneration == 0u){
                const GpuSubmissionPacketId packet = planAccess.packetForTask(task);
                GpuRecordingAttemptScope provisionalAttempt;
                if(!graph.beginRecordingAttempt(compiledGraph, packet, declarationAccess, planAccess, provisionalAttempt))
                    return;
                recordingAttemptGeneration = graph.recordingAttemptGeneration();
                if(!transaction.bindRecordingAttemptWithinSubmissionOperation(graph, compiledGraph, recordingAttemptGeneration, &provisionalAttempt))
                    return;
                provisionalAttempt.complete();
            }
            transaction.rejectTaskWithinSubmissionOperation(graph, declarationAccess, compiledGraph, planAccess, task, recordingAttemptGeneration);
        }
    };
    GpuSubmissionPacketId packet;
    {
        GpuTaskGraph::DeclarationReadView declarationAccess = GpuTaskGraph::DeclarationReadView::TryAcquire(graph);
        if(!declarationAccess.valid())
            return false;
        packet = planAccess.packetForTask(task);
        compositeScope.setFailedPacket(packet);
        if(!planAccess.validFor(declarationAccess) || !transaction.validFor(planAccess) || !planAccess.taskJoinsAcceptedQueueFrontier(task)){
            rejectTask(declarationAccess);
            return false;
        }
        if(!prepareRecordingAttemptAndBindTransactionWithinSubmissionOperation(compiledGraph, packet, artifactOperation, declarationAccess, planAccess, recorder.m_timingRecorder, graph, recordedGraph, transaction))
            return false;
    }
    if(!transaction.waitForSubmissionPublicationAndHasAcceptedPacketsWithinSubmissionOperation()){
        if(outFailedPacket)
            *outFailedPacket = packet;
        GpuTaskGraph::DeclarationReadView rejectionDeclarations = GpuTaskGraph::DeclarationReadView::TryAcquire(graph);
        rejectTask(rejectionDeclarations);
        return false;
    }

    return recordAndSubmitTaskWithinSubmissionOperation(compiledGraph, planAccess, artifactOperation, recorder, task, nullptr, scratchArena, graph, recordedGraph, transaction, outFailedPacket);
}


b8 GpuTaskScheduler::recordAndSubmitTask(
    const GpuCompiledGraph& compiledGraph,
    const GpuNativePacketRecorder& recorder,
    const GpuTaskId task,
    const GpuTaskGraphTaskAcceptedCallback* const acceptedCallback,
    Alloc::ScratchArena& scratchArena,
    GpuTaskGraph& graph,
    GpuRecordedGraph& recordedGraph,
    GpuGraphSubmissionTransaction& transaction,
    GpuSubmissionPacketId* const outFailedPacket
)const{
    if(outFailedPacket)
        *outFailedPacket = {};
    DeviceOperation deviceOperation(*this);
    if(!deviceOperation.m_admitted || &recorder.m_device != &device())
        return false;

    CompositeSubmissionOperationScope compositeScope(graph, transaction, compiledGraph, recordedGraph, outFailedPacket);
    if(!compositeScope.valid())
        return false;
    const GpuCompiledGraph::ReadView& planAccess = compositeScope.planAccess();
    const GpuRecordedGraph::ArtifactOperation& artifactOperation = compositeScope.artifactOperation();

    {
        GpuTaskGraph::DeclarationReadView declarationAccess = GpuTaskGraph::DeclarationReadView::TryAcquire(graph);
        if(!planAccess.validFor(declarationAccess) || !transaction.validFor(planAccess) || !planAccess.findTask(task).valid())
            return false;

        const GpuSubmissionPacketId packet = planAccess.packetForTask(task);
        compositeScope.setFailedPacket(packet);
        if(!prepareRecordingAttemptAndBindTransactionWithinSubmissionOperation(compiledGraph, packet, artifactOperation, declarationAccess, planAccess, recorder.m_timingRecorder, graph, recordedGraph, transaction))
            return false;
    }

    return recordAndSubmitTaskWithinSubmissionOperation(compiledGraph, planAccess, artifactOperation, recorder, task, acceptedCallback, scratchArena, graph, recordedGraph, transaction, outFailedPacket);
}


b8 GpuTaskScheduler::recordPacketRange(
    const GpuTaskGraph& graph,
    const GpuTaskGraph::DeclarationReadView& declarationAccess,
    const GpuCompiledGraph& compiledGraph,
    const GpuCompiledGraph::ReadView& planAccess,
    const GpuRecordedGraph::ArtifactOperation& artifactOperation,
    const GpuNativePacketRecorder& recorder,
    const GpuSubmissionPacketRange& range,
    CpuTaskScheduler* const readyFrontierScheduler,
    Alloc::ScratchArena& scratchArena,
    GpuRecordedGraph& recordedGraph,
    GpuCommandIrCapture* const commandIrCapture,
    GpuSubmissionPacketId* const outFailedPacket
)const{
    return readyFrontierScheduler
        ? recorder.recordPacketRangeInReadyFrontiersWithAccess(graph, declarationAccess, compiledGraph, planAccess, artifactOperation, range, true, *readyFrontierScheduler, scratchArena, recordedGraph, outFailedPacket, commandIrCapture)
        : recorder.recordPacketRangeInCompileOrderWithAccess(graph, declarationAccess, compiledGraph, planAccess, artifactOperation, range, true, scratchArena, recordedGraph, outFailedPacket, commandIrCapture)
    ;
}


b8 GpuTaskScheduler::recordAndSubmitTaskWithinSubmissionOperation(
    const GpuCompiledGraph& compiledGraph,
    const GpuCompiledGraph::ReadView& planAccess,
    const GpuRecordedGraph::ArtifactOperation& artifactAccess,
    const GpuNativePacketRecorder& recorder,
    const GpuTaskId task,
    const GpuTaskGraphTaskAcceptedCallback* const acceptedCallback,
    Alloc::ScratchArena& scratchArena,
    GpuTaskGraph& graph,
    GpuRecordedGraph& recordedGraph,
    GpuGraphSubmissionTransaction& transaction,
    GpuSubmissionPacketId* const outFailedPacket
)const{
    if(!planAccess.validFor(compiledGraph) || !artifactAccess.exclusiveFor(recordedGraph) || !GpuGraphSubmissionTransaction::SubmissionOperation::ActiveExclusiveFor(transaction))
        return false;

    GpuTaskGraph::DeclarationReadView declarationAccess = GpuTaskGraph::DeclarationReadView::TryAcquire(graph);
    if(!planAccess.validFor(declarationAccess) || !transaction.validFor(planAccess) || !planAccess.findTask(task).valid())
        return false;

    const u64 recordingAttemptGeneration = recordedGraph.recordingAttemptGeneration();
    if(recordingAttemptGeneration == 0u || !graph.matchesRecordingAttempt(compiledGraph, recordingAttemptGeneration))
        return false;

    const auto rejectTask = [&]{
        transaction.rejectTaskWithinSubmissionOperation(graph, declarationAccess, compiledGraph, planAccess, task, recordingAttemptGeneration);
    };
    if(acceptedCallback && (!acceptedCallback->invoke || acceptedCallback->task != task)){
        rejectTask();
        return false;
    }

    const GpuSubmissionPacketRange taskPacketRange = planAccess.packetRangeForTasks(task, task);
    GpuSubmissionPacketId failedPacket;
    if(!recorder.recordPacketRangeInCompileOrderWithAccess(graph, declarationAccess, compiledGraph, planAccess, artifactAccess, taskPacketRange, true, scratchArena, recordedGraph, &failedPacket, nullptr)){
        if(outFailedPacket)
            *outFailedPacket = failedPacket;
        rejectTask();
        return false;
    }

    if(!submitPacketRangeWithinSubmissionOperation(
        declarationAccess,
        compiledGraph,
        planAccess,
        recordedGraph,
        artifactAccess,
        taskPacketRange,
        {},
        Span<const GpuTaskGraphTaskAcceptedCallback>(acceptedCallback, acceptedCallback ? 1u : 0u),
        {},
        nullptr,
        scratchArena,
        graph,
        transaction,
        &failedPacket
    )){
        if(outFailedPacket)
            *outFailedPacket = failedPacket;
        rejectTask();
        return false;
    }
    return true;
}


b8 GpuTaskScheduler::prepareRecordingAttemptAndBindTransactionWithinSubmissionOperation(
    const GpuCompiledGraph& compiledGraph,
    const GpuSubmissionPacketId packet,
    const GpuRecordedGraph::ArtifactOperation& artifactAccess,
    const GpuTaskGraph::DeclarationReadView& declarationAccess,
    const GpuCompiledGraph::ReadView& planAccess,
    GpuTimingRecorder* const timingRecorder,
    GpuTaskGraph& graph,
    GpuRecordedGraph& recordedGraph,
    GpuGraphSubmissionTransaction& transaction
)const{
    if(
        !planAccess.validFor(compiledGraph)
        || !artifactAccess.exclusiveFor(recordedGraph)
        || !GpuGraphSubmissionTransaction::SubmissionOperation::ActiveExclusiveFor(transaction)
        || !declarationAccess.validFor(graph)
        || !planAccess.validFor(declarationAccess)
        || !planAccess.validPacket(packet)
        || !transaction.validFor(planAccess)
    )
        return false;
    if(recordedGraph.validForWithinArtifactOperation(graph, declarationAccess, compiledGraph, planAccess, artifactAccess)){
        GpuTimingRecorder* const artifactTimingRecorder = recordedGraph.timingRecorderWithinArtifactOperation(artifactAccess);
        if(artifactTimingRecorder && artifactTimingRecorder != timingRecorder)
            return false;
        return transaction.bindRecordingAttemptWithinSubmissionOperation(graph, compiledGraph, recordedGraph.recordingAttemptGenerationWithinArtifactOperation(artifactAccess));
    }
    if(!recordedGraph.prepareRecordingStorageCandidate(compiledGraph, planAccess, timingRecorder))
        return false;

    GpuRecordingAttemptScope provisionalAttempt;
    if(!graph.beginRecordingAttempt(compiledGraph, packet, declarationAccess, planAccess, provisionalAttempt))
        return false;
    if(!provisionalAttempt.m_graph)
        return false;

    if(!transaction.bindRecordingAttemptWithinSubmissionOperation(graph, compiledGraph, provisionalAttempt.m_recordingAttemptGeneration, &provisionalAttempt))
        return false;
    recordedGraph.publishStorageCandidate(&graph, compiledGraph, planAccess, provisionalAttempt.m_recordingAttemptGeneration, artifactAccess);
    provisionalAttempt.complete();
    return recordedGraph.validForWithinArtifactOperation(graph, declarationAccess, compiledGraph, planAccess, artifactAccess);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

