// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "task_graph.h"

#include <core/task/gpu/compiler/compiler.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


u64 GpuTaskGraph::recordingAttemptGeneration()const noexcept{
    NothrowScopedLock lock(m_lifecycleMutex);
    return m_activeRecordingAttemptGeneration.load(MemoryOrder::relaxed);
}

b8 GpuTaskGraph::beginRecordingAttempt(const GpuCompiledGraph& compiledGraph, const GpuSubmissionPacketId packet, const DeclarationReadView& declarationAccess, const GpuCompiledGraph::ReadView& planAccess, GpuRecordingAttemptScope& outAttempt)const noexcept{
    if(!packet.valid())
        return false;
    return beginRecordingAttemptRange(compiledGraph, GpuSubmissionPacketRange{ packet, 1u }, declarationAccess, planAccess, outAttempt);
}

b8 GpuTaskGraph::beginRecordingAttemptRange(
    const GpuCompiledGraph& compiledGraph,
    const GpuSubmissionPacketRange& range,
    const DeclarationReadView& declarationAccess,
    const GpuCompiledGraph::ReadView& planAccess,
    GpuRecordingAttemptScope& outAttempt
)const noexcept{
    if(!declarationAccess.validFor(*this) || !planAccess.validFor(compiledGraph) || !range.valid())
        return false;

    NothrowScopedLock lock(m_lifecycleMutex);
    const u64 activeAttemptGeneration = m_activeRecordingAttemptGeneration.load(MemoryOrder::relaxed);
    const u64 activePlanGeneration = m_activeRecordingPlanGeneration.load(MemoryOrder::relaxed);
    const b8 continuingPreparation = outAttempt.validPreparationWithinLock(*this, compiledGraph, activeAttemptGeneration, m_activeRecordingPreparationSerial);
    if(
        (m_declarationAdmissionState.load(MemoryOrder::acquire) & (s_AdmissionTeardownBit | s_AdmissionWriterMask)) != 0u
        || m_activeDiscardNotificationCount != 0u
        || m_submissionBindingState == SubmissionBindingState::ExceptionClosing
        || (m_activeRecordingPreparationSerial != 0u && !continuingPreparation)
    )
        return false;

    if(!planAccess.validFor(declarationAccess) || !planAccess.validPacketRange(range))
        return false;

    const usize rangeBegin = range.first.index;
    const usize rangeEnd = rangeBegin + range.packetCount;
    for(usize packetIndex = rangeBegin; packetIndex < rangeEnd; ++packetIndex){
        const GpuSubmissionPacketId packetID = planAccess.packetIdAt(packetIndex);
        const GpuCompiledPacketView packetView = planAccess.packetWithTasks(packetID);
        if(!packetView.valid())
            return false;
        const GpuSubmissionPacket& packetPlan = *packetView.plan;
        const GpuTaskId* const tasks = packetView.tasks;
        for(usize taskIndex = 0u; taskIndex < packetPlan.taskCount; ++taskIndex){
            if(!validTask(tasks[taskIndex]))
                return false;
        }
    }

    const u64 requestedPlanGeneration = range.first.generation;
    const b8 samePlan = m_activeCompiledGraph == &compiledGraph && activePlanGeneration == requestedPlanGeneration;
    if(samePlan && m_submissionBindingState != SubmissionBindingState::Resolved){
        if(!compiledGraph.beginRecordingAttemptRange(*this, declarationAccess, range, requestedPlanGeneration, activeAttemptGeneration, 0u, planAccess))
            return false;

        b8 selectedTaskWasDiscarded = false;
        for(usize packetIndex = rangeBegin; packetIndex < rangeEnd; ++packetIndex){
            const GpuSubmissionPacketId packetID = planAccess.packetIdAt(packetIndex);
            const GpuCompiledPacketView packetView = planAccess.packetWithTasks(packetID);
            const GpuSubmissionPacket& packetPlan = *packetView.plan;
            const GpuTaskId* const tasks = packetView.tasks;
            for(usize taskIndex = 0u; taskIndex < packetPlan.taskCount; ++taskIndex){
                const GpuTaskNode& task = m_tasks[tasks[taskIndex].index];
                if(task.lifecycleAttemptGeneration != activeAttemptGeneration)
                    return false;
                const TaskLifecycleState::Enum state = task.lifecycleState();
                if(state == TaskLifecycleState::Recording || state == TaskLifecycleState::Recorded || state == TaskLifecycleState::Submitting || state == TaskLifecycleState::Accepting || state == TaskLifecycleState::Accepted)
                    return false;
                if(state == TaskLifecycleState::Discarded)
                    selectedTaskWasDiscarded = true;
            }
        }
        if(!selectedTaskWasDiscarded)
            return true;
    }

    if(m_submissionBindingState == SubmissionBindingState::Active || m_submissionBindingState == SubmissionBindingState::ExceptionClosing)
        return false;
    if(m_activeRecordingPreparationSerial != 0u)
        return false;

    for(const GpuTaskNode& task : m_tasks){
        const TaskLifecycleState::Enum state = task.lifecycleState();
        if(
            task.lifecycleAttemptGeneration != activeAttemptGeneration
            || state == TaskLifecycleState::Recording
            || state == TaskLifecycleState::Recorded
            || state == TaskLifecycleState::Submitting
            || state == TaskLifecycleState::Accepting
            || state == TaskLifecycleState::Accepted
        )
            return false;
        if(activePlanGeneration != 0u && state != TaskLifecycleState::Discarded)
            return false;
    }

    const b8 previousPlanWasActive = activePlanGeneration != 0u;
    const u64 nextRecordingAttemptGeneration = AllocateGeneration();
    const u64 preparationSerial = AllocateGeneration();
    FOUNDATION_ASSERT(nextRecordingAttemptGeneration != 0u && preparationSerial != 0u);
    const u64 previousRecordingAttemptGeneration = samePlan && m_submissionBindingState == SubmissionBindingState::None ? activeAttemptGeneration : 0u;
    if(!compiledGraph.beginRecordingAttemptRange(*this, declarationAccess, range, requestedPlanGeneration, nextRecordingAttemptGeneration, previousRecordingAttemptGeneration, planAccess))
        return false;

    if(m_activeCompiledGraph && m_activeCompiledGraph != &compiledGraph && m_submissionBindingState == SubmissionBindingState::None){
        const b8 previousAttemptResolved = m_activeCompiledGraph->resolveRecordingAttempt(*this, activePlanGeneration, activeAttemptGeneration);
        if(!previousAttemptResolved){
            const b8 candidateResolved = compiledGraph.resolveRecordingAttempt(*this, requestedPlanGeneration, nextRecordingAttemptGeneration);
            FOUNDATION_FATAL_ASSERT_MSG(candidateResolved, "Failed plan switch must release its candidate exact-plan lease");
            return false;
        }
    }

    m_activeCompiledGraph = &compiledGraph;
    m_activeRecordingPlanGeneration.store(requestedPlanGeneration, MemoryOrder::release);
    m_declarationAdmissionState.fetch_or(s_AdmissionPlanActiveBit, MemoryOrder::acq_rel);
    m_hasTaskLifecycleActivity = true;
    m_activeRecordingAttemptGeneration.store(nextRecordingAttemptGeneration, MemoryOrder::release);
    m_activeRecordingPreparationSerial = preparationSerial;
    m_activeSubmissionBinding = {};
    m_submissionBindingState = SubmissionBindingState::None;
    for(const GpuTaskNode& task : m_tasks){
        task.lifecycleAttemptGeneration = nextRecordingAttemptGeneration;
        task.recordingClaimGeneration = 0u;
        task.submissionClaimGeneration = 0u;
        task.discardNotificationGeneration = 0u;
        task.setLifecycle(TaskLifecycleState::Declared);
    }
    outAttempt.activateWithinLock(*this, compiledGraph, nextRecordingAttemptGeneration, preparationSerial, previousPlanWasActive);
    return true;
}


void GpuTaskGraph::cancelRecordingAttempt(GpuRecordingAttemptScope& attempt)const noexcept{
    NothrowScopedLock lock(m_lifecycleMutex);
    const u64 activePlanGeneration = m_activeRecordingPlanGeneration.load(MemoryOrder::relaxed);
    const u64 activeAttemptGeneration = m_activeRecordingAttemptGeneration.load(MemoryOrder::relaxed);
    const b8 attemptValid = attempt.m_graph == this
        && attempt.m_compiledGraph
        && m_activeCompiledGraph == attempt.m_compiledGraph
        && activeAttemptGeneration == attempt.m_recordingAttemptGeneration
        && m_activeRecordingPreparationSerial == attempt.m_preparationSerial
        && m_submissionBindingState == SubmissionBindingState::None
        && !m_activeSubmissionBinding.valid()
        && m_activeDiscardNotificationCount == 0u
    ;
    b8 tasksUnclaimed = attemptValid;
    for(const GpuTaskNode& task : m_tasks){
        const u16 lifecycleWord = task.loadLifecycleWord();
        tasksUnclaimed = tasksUnclaimed
            && task.lifecycleAttemptGeneration == attempt.m_recordingAttemptGeneration
            && GpuTaskNode::DecodeLifecycleState(lifecycleWord) == TaskLifecycleState::Declared
            && task.recordingClaimGeneration == 0u
            && task.submissionClaimGeneration == 0u
            && !GpuTaskNode::DecodeRecordThunkInProgress(lifecycleWord)
            && !GpuTaskNode::DecodeRecordThunkCompleted(lifecycleWord)
        ;
    }
    FOUNDATION_FATAL_ASSERT_MSG(tasksUnclaimed, "provisional recording attempt cancellation requires unclaimed graph tasks");

    const b8 candidateResolved = attempt.m_compiledGraph->resolveRecordingAttempt(*this, activePlanGeneration, attempt.m_recordingAttemptGeneration);
    FOUNDATION_FATAL_ASSERT_MSG(candidateResolved, "provisional recording attempt cancellation must release its exact plan lease");

    const b8 restoreDiscardedTasks = attempt.m_previousPlanWasActive;
    const u64 restoredAttemptGeneration = AllocateGeneration();
    m_activeCompiledGraph = nullptr;
    m_activeRecordingPlanGeneration.store(0u, MemoryOrder::release);
    m_activeRecordingAttemptGeneration.store(restoredAttemptGeneration, MemoryOrder::release);
    m_activeRecordingPreparationSerial = 0u;
    m_activeSubmissionBinding = {};
    m_submissionBindingState = SubmissionBindingState::None;
    for(const GpuTaskNode& task : m_tasks){
        task.lifecycleAttemptGeneration = restoredAttemptGeneration;
        task.recordingClaimGeneration = 0u;
        task.submissionClaimGeneration = 0u;
        task.discardNotificationGeneration = 0u;
        task.setLifecycle(restoreDiscardedTasks ? TaskLifecycleState::Discarded : TaskLifecycleState::Declared);
    }
    m_declarationAdmissionState.fetch_and(~s_AdmissionPlanActiveBit, MemoryOrder::acq_rel);
    attempt.completeWithinLock();
}


void GpuTaskGraph::completeRecordingPreparation(GpuRecordingAttemptScope& attempt)const noexcept{
    NothrowScopedLock lock(m_lifecycleMutex);
    const b8 preparationValid = attempt.m_compiledGraph && attempt.validPreparationWithinLock(*this, *attempt.m_compiledGraph, m_activeRecordingAttemptGeneration.load(MemoryOrder::relaxed), m_activeRecordingPreparationSerial);
    FOUNDATION_FATAL_ASSERT_MSG(preparationValid, "Recording preparation completion requires its exact active capability");

    m_activeRecordingPreparationSerial = 0u;
    attempt.completeWithinLock();
}

b8 GpuTaskGraph::matchesRecordingAttempt(const GpuCompiledGraph& compiledGraph, const u64 recordingAttemptGeneration)const noexcept{
    NothrowScopedLock lock(m_lifecycleMutex);
    const u64 activePlanGeneration = m_activeRecordingPlanGeneration.load(MemoryOrder::relaxed);
    return
        recordingAttemptGeneration != 0u
        && !isTeardownInProgress(MemoryOrder::relaxed)
        && m_activeCompiledGraph == &compiledGraph
        && activePlanGeneration != 0u
        && m_activeRecordingAttemptGeneration.load(MemoryOrder::relaxed) == recordingAttemptGeneration
        && m_activeRecordingPreparationSerial == 0u
        && compiledGraph.matchesRecordingAttempt(*this, activePlanGeneration, recordingAttemptGeneration)
    ;
}


b8 GpuTaskGraph::resolveRecordingAttemptIfTerminal(const GpuCompiledGraph& compiledGraph, const u64 recordingAttemptGeneration)const noexcept{
    NothrowScopedLock lock(m_lifecycleMutex);
    const u64 activePlanGeneration = m_activeRecordingPlanGeneration.load(MemoryOrder::relaxed);
    if(
        isTeardownInProgress(MemoryOrder::relaxed)
        || m_activeCompiledGraph != &compiledGraph
        || activePlanGeneration == 0u
        || m_activeRecordingAttemptGeneration.load(MemoryOrder::relaxed) != recordingAttemptGeneration
        || m_activeRecordingPreparationSerial != 0u
    )
        return false;
    if(m_submissionBindingState != SubmissionBindingState::None)
        return true;
    if(m_activeDiscardNotificationCount != 0u)
        return true;
    for(const GpuTaskNode& task : m_tasks){
        if(task.lifecycleAttemptGeneration != recordingAttemptGeneration || task.lifecycleState() != TaskLifecycleState::Discarded)
            return true;
    }
    if(!compiledGraph.resolveRecordingAttempt(*this, activePlanGeneration, recordingAttemptGeneration))
        return false;
    m_submissionBindingState = SubmissionBindingState::Resolved;
    return true;
}


b8 GpuTaskGraph::bindSubmissionTransaction(const GpuCompiledGraph& compiledGraph, const u64 recordingAttemptGeneration, const GpuGraphSubmissionBinding& submissionBinding, const GpuRecordingAttemptScope* const preparationAttempt)const noexcept{
    if(!submissionBinding.valid())
        return false;

    NothrowScopedLock lock(m_lifecycleMutex);
    const u64 activePlanGeneration = m_activeRecordingPlanGeneration.load(MemoryOrder::relaxed);
    if(isTeardownInProgress(MemoryOrder::relaxed) || m_activeCompiledGraph != &compiledGraph || m_activeRecordingAttemptGeneration.load(MemoryOrder::relaxed) != recordingAttemptGeneration)
        return false;
    if(m_activeRecordingPreparationSerial != 0u){
        if(!preparationAttempt || !preparationAttempt->validPreparationWithinLock(*this, compiledGraph, recordingAttemptGeneration, m_activeRecordingPreparationSerial))
            return false;
    }else if(preparationAttempt){
        return false;
    }
    if(m_submissionBindingState == SubmissionBindingState::Resolved || m_submissionBindingState == SubmissionBindingState::ExceptionClosing)
        return false;
    if(m_submissionBindingState == SubmissionBindingState::Active){
        return m_activeSubmissionBinding == submissionBinding && compiledGraph.matchesSubmissionTransaction(*this, activePlanGeneration, recordingAttemptGeneration, submissionBinding);
    }
    if(m_submissionBindingState != SubmissionBindingState::None || m_activeSubmissionBinding.valid())
        return false;
    if(!compiledGraph.bindSubmissionTransaction(*this, activePlanGeneration, recordingAttemptGeneration, submissionBinding))
        return false;
    m_activeSubmissionBinding = submissionBinding;
    m_submissionBindingState = SubmissionBindingState::Active;
    return true;
}


b8 GpuTaskGraph::matchesSubmissionTransaction(const GpuCompiledGraph& compiledGraph, const u64 recordingAttemptGeneration, const GpuGraphSubmissionBinding& submissionBinding)const noexcept{
    NothrowScopedLock lock(m_lifecycleMutex);
    return
        submissionBinding.valid()
        && !isTeardownInProgress(MemoryOrder::relaxed)
        && m_activeCompiledGraph == &compiledGraph
        && m_activeRecordingAttemptGeneration.load(MemoryOrder::relaxed) == recordingAttemptGeneration
        && m_activeRecordingPreparationSerial == 0u
        && m_submissionBindingState != SubmissionBindingState::None
        && m_activeSubmissionBinding == submissionBinding
        && compiledGraph.matchesSubmissionTransaction(*this, m_activeRecordingPlanGeneration.load(MemoryOrder::relaxed), recordingAttemptGeneration, submissionBinding)
    ;
}


b8 GpuTaskGraph::resolveSubmissionTransaction(const GpuCompiledGraph& compiledGraph, const u64 recordingAttemptGeneration, const GpuGraphSubmissionBinding& submissionBinding)const noexcept{
    NothrowScopedLock lock(m_lifecycleMutex);
    if(
        !submissionBinding.valid()
        || isTeardownInProgress(MemoryOrder::relaxed)
        || m_activeCompiledGraph != &compiledGraph
        || m_activeRecordingAttemptGeneration.load(MemoryOrder::relaxed) != recordingAttemptGeneration
        || m_activeRecordingPreparationSerial != 0u
        || m_activeSubmissionBinding != submissionBinding
    )
        return false;
    if(m_submissionBindingState == SubmissionBindingState::Resolved)
        return true;
    if(m_submissionBindingState != SubmissionBindingState::Active && m_submissionBindingState != SubmissionBindingState::ExceptionClosing)
        return false;
    if(!compiledGraph.resolveSubmissionTransaction(*this, m_activeRecordingPlanGeneration.load(MemoryOrder::relaxed), recordingAttemptGeneration, submissionBinding))
        return false;
    m_submissionBindingState = SubmissionBindingState::Resolved;
    return true;
}

b8 GpuTaskGraph::beginSubmissionExceptionClosing(const GpuCompiledGraph& compiledGraph, const u64 recordingAttemptGeneration, const GpuGraphSubmissionBinding& submissionBinding)const noexcept{
    if(recordingAttemptGeneration == 0u || !submissionBinding.valid())
        return false;

    NothrowScopedLock lock(m_lifecycleMutex);
    const u64 activePlanGeneration = m_activeRecordingPlanGeneration.load(MemoryOrder::relaxed);
    const b8 exactBinding = !isTeardownInProgress(MemoryOrder::relaxed)
        && m_activeCompiledGraph == &compiledGraph
        && activePlanGeneration != 0u
        && m_activeRecordingAttemptGeneration.load(MemoryOrder::relaxed) == recordingAttemptGeneration
        && m_activeRecordingPreparationSerial == 0u
        && m_activeSubmissionBinding == submissionBinding
    ;
    if(!exactBinding)
        return false;
    if(m_submissionBindingState == SubmissionBindingState::ExceptionClosing)
        return true;
    if(m_submissionBindingState != SubmissionBindingState::Active)
        return false;
    if(!compiledGraph.matchesSubmissionTransaction(*this, activePlanGeneration, recordingAttemptGeneration, submissionBinding))
        return false;
    m_submissionBindingState = SubmissionBindingState::ExceptionClosing;
    return true;
}

b8 GpuTaskGraph::waitForSubmissionExceptionRecordingClaims(const GpuCompiledGraph& compiledGraph, const u64 recordingAttemptGeneration, const GpuGraphSubmissionBinding& submissionBinding)const noexcept{
    if(recordingAttemptGeneration == 0u || !submissionBinding.valid())
        return false;

    b8 registeredWaiter = false;
    const auto releaseWaiterWithinLock = [&]()noexcept{
        if(!registeredWaiter)
            return;
        FOUNDATION_FATAL_ASSERT_MSG(m_exceptionRecordingClaimWaiters != 0u, "exception recording claim waiter count must remain balanced");
        --m_exceptionRecordingClaimWaiters;
        registeredWaiter = false;
    };

    for(;;){
        u32 activeClaimCount = 0u;
        {
            NothrowScopedLock lock(m_lifecycleMutex);
            const b8 exactBinding =
                !isTeardownInProgress(MemoryOrder::relaxed)
                && m_activeCompiledGraph == &compiledGraph
                && m_activeRecordingAttemptGeneration.load(MemoryOrder::relaxed) == recordingAttemptGeneration
                && m_activeSubmissionBinding == submissionBinding
            ;
            if(!exactBinding){
                releaseWaiterWithinLock();
                return false;
            }
            if(m_submissionBindingState == SubmissionBindingState::Resolved){
                releaseWaiterWithinLock();
                return true;
            }
            if(m_submissionBindingState != SubmissionBindingState::ExceptionClosing){
                releaseWaiterWithinLock();
                return false;
            }
            activeClaimCount = m_activePacketRecordingClaimCount.load(MemoryOrder::acquire);
            if(activeClaimCount == 0u){
                releaseWaiterWithinLock();
                return true;
            }
            if(!registeredWaiter){
                FOUNDATION_FATAL_ASSERT_MSG(m_exceptionRecordingClaimWaiters != Limit<u32>::s_Max, "exception recording claim waiter count overflowed");
                ++m_exceptionRecordingClaimWaiters;
                registeredWaiter = true;
            }
        }
        m_activePacketRecordingClaimCount.wait(activeClaimCount, MemoryOrder::acquire);
    }
}

b8 GpuTaskGraph::validForDeviceGeneration(const u16 deviceGeneration)const noexcept{
    if(deviceGeneration == 0u)
        return false;

    const auto validStateSource = [deviceGeneration](const CommandListResourceStateHandoff* const states)noexcept{
        return !states || !states->valid() || states->validForDeviceGeneration(deviceGeneration);
    };

    for(const GpuTaskNode& task : m_tasks){
        if(task.commands.externalQueue.valid() && task.commands.externalQueue.deviceGeneration != deviceGeneration)
            return false;
    }
    for(const GpuGraphResourceNode& resource : m_resources){
        if(
            (resource.texture != nullptr && resource.deviceGeneration != deviceGeneration)
            || (resource.buffer != nullptr && resource.deviceGeneration != deviceGeneration)
            || (resource.accelStruct != nullptr && resource.deviceGeneration != deviceGeneration)
            || (resource.directConsumerQueue.valid() && resource.directConsumerQueue.deviceGeneration != deviceGeneration)
        )
            return false;
    }
    for(const GpuTaskGraphInitialOwnerHandoffSourceView& source : m_initialOwnerHandoffSources){
        if(!validStateSource(source.stateSource))
            return false;
    }
    for(const GpuGraphPipelineNode& pipeline : m_pipelines){
        if(
            (pipeline.graphicsPipeline != nullptr && pipeline.deviceGeneration != deviceGeneration)
            || (pipeline.computePipeline != nullptr && pipeline.deviceGeneration != deviceGeneration)
            || (pipeline.meshletPipeline != nullptr && pipeline.deviceGeneration != deviceGeneration)
            || (pipeline.rayTracingPipeline != nullptr && pipeline.deviceGeneration != deviceGeneration)
        )
            return false;
    }
    if(m_externalCompletionDeviceGeneration != 0u && m_externalCompletionDeviceGeneration != deviceGeneration)
        return false;
    for(const GpuUploadStagingSlice& slice : m_uploadStagingSlices){
        if(!slice.valid() || slice.deviceGeneration != deviceGeneration)
            return false;
    }
    return true;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

