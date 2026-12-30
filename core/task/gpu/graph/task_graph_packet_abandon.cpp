// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "task_graph.h"

#include <core/task/gpu/compiler/compiler.h>

#include <global/termination.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 GpuTaskGraph::discardUnacceptedPacket(const GpuCompiledGraph& compiledGraph, const GpuCompiledGraph::ReadView& planAccess, const GpuSubmissionPacketId packet, const u64 recordingAttemptGeneration, const GpuGraphSubmissionBinding& submissionBinding)const{
    Expected<GpuCompiledPacketView> packetView = MakeUnexpected(Failure{});
    if(!(packetView = ResolvePacketView(compiledGraph, planAccess, packet)) || recordingAttemptGeneration == 0u || !submissionBinding.valid())
        return false;
    const GpuSubmissionPacket& packetPlan = *packetView->plan;
    const GpuTaskId* const tasks = packetView->tasks;

    DiscardNotificationScope notification(*this);
    u64 notificationGeneration = 0u;
    {
        ScopedLock lock(m_lifecycleMutex);
        if(!matchesPacketAttemptWithinLock(compiledGraph, planAccess.planGeneration(), recordingAttemptGeneration) || m_activeSubmissionBinding != submissionBinding || m_submissionBindingState == SubmissionBindingState::ExceptionClosing)
            return false;

        b8 hasUnacceptedTask = false;
        for(usize taskIndex = 0u; taskIndex < packetPlan.taskCount; ++taskIndex){
            if(!validTask(tasks[taskIndex]))
                return false;
            const GpuTaskNode& task = m_tasks[tasks[taskIndex].index];
            const TaskLifecycleState::Enum state = task.lifecycleState();
            if((state != TaskLifecycleState::Declared && state != TaskLifecycleState::Recorded && state != TaskLifecycleState::Discarded) || task.lifecycleAttemptGeneration != recordingAttemptGeneration)
                return false;
            if(state != TaskLifecycleState::Discarded)
                hasUnacceptedTask = true;
        }
        if(!hasUnacceptedTask)
            return true;

        notificationGeneration = AllocateGeneration();
        notification.activateWithinLock();
        for(usize taskIndex = 0u; taskIndex < packetPlan.taskCount; ++taskIndex){
            const GpuTaskNode& task = m_tasks[tasks[taskIndex].index];
            if(task.lifecycleState() != TaskLifecycleState::Discarded){
                task.recordingClaimGeneration = 0u;
                task.submissionClaimGeneration = 0u;
                task.discardNotificationGeneration = notificationGeneration;
                task.setLifecycle(TaskLifecycleState::Discarded);
            }
        }
    }

    for(usize taskIndex = 0u; taskIndex < packetPlan.taskCount; ++taskIndex){
        const GpuTaskNode& task = m_tasks[tasks[taskIndex].index];
        if(task.discardNotificationGeneration == notificationGeneration && task.payload && task.discardPayload)
            task.discardPayload(task.payload);
    }
    return true;
}


b8 GpuTaskGraph::abandonUnacceptedPacketWithoutCallbacks(
    const GpuCompiledGraph& compiledGraph,
    const GpuCompiledGraph::ReadView& planAccess,
    const GpuSubmissionPacketId packet,
    const u64 recordingAttemptGeneration,
    const GpuGraphSubmissionBinding& submissionBinding
)const noexcept{
    Expected<GpuCompiledPacketView> packetView = MakeUnexpected(Failure{});
    if(!(packetView = ResolvePacketView(compiledGraph, planAccess, packet)) || recordingAttemptGeneration == 0u || !submissionBinding.valid())
        return false;
    const GpuSubmissionPacket& packetPlan = *packetView->plan;
    const GpuTaskId* const tasks = packetView->tasks;

    NothrowScopedLock lock(m_lifecycleMutex);
    if(!matchesPacketAttemptWithinLock(compiledGraph, planAccess.planGeneration(), recordingAttemptGeneration) || m_activeSubmissionBinding != submissionBinding)
        return false;

    for(usize taskIndex = 0u; taskIndex < packetPlan.taskCount; ++taskIndex){
        if(!validTask(tasks[taskIndex]))
            return false;
        const GpuTaskNode& task = m_tasks[tasks[taskIndex].index];
        const u16 lifecycleWord = task.loadLifecycleWord();
        const TaskLifecycleState::Enum state = GpuTaskNode::DecodeLifecycleState(lifecycleWord);
        if(
            (state != TaskLifecycleState::Declared && state != TaskLifecycleState::Recorded && state != TaskLifecycleState::Discarded)
            || task.lifecycleAttemptGeneration != recordingAttemptGeneration
            || GpuTaskNode::DecodeRecordThunkInProgress(lifecycleWord)
        )
            return false;
    }
    discardPacketTasksWithinLock(Span<const GpuTaskId>(tasks, packetPlan.taskCount));
    return true;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

