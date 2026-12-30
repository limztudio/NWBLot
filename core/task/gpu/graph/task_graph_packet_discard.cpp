// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "task_graph.h"

#include <core/task/gpu/compiler/compiler.h>

#include <global/termination.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 GpuTaskGraph::abandonPacketRecordingWithoutCallbacks(const GpuCompiledGraph& compiledGraph, const GpuCompiledGraph::ReadView& planAccess, const GpuSubmissionPacketId packet, GpuPacketRecordingLease& lease)const noexcept{
    const auto packetView = ResolveLeasedPacketView(compiledGraph, planAccess, packet, lease);
    if(!packetView)
        return false;
    const GpuSubmissionPacket& packetPlan = *packetView->plan;
    const GpuTaskId* const tasks = packetView->tasks;

    NothrowScopedLock lock(m_lifecycleMutex);
    if(!matchesPacketAttemptWithinLock(compiledGraph, planAccess.planGeneration(), lease.m_recordingAttemptGeneration))
        return false;
    for(usize taskIndex = 0u; taskIndex < packetPlan.taskCount; ++taskIndex){
        const GpuTaskNode& task = m_tasks[tasks[taskIndex].index];
        const u16 lifecycleWord = task.loadLifecycleWord();
        if(
            GpuTaskNode::DecodeLifecycleState(lifecycleWord) != TaskLifecycleState::Recording
            || task.lifecycleAttemptGeneration != lease.m_recordingAttemptGeneration
            || task.recordingClaimGeneration != lease.m_claimGeneration
            || GpuTaskNode::DecodeRecordThunkInProgress(lifecycleWord)
        )
            return false;
    }
    discardPacketTasksWithinLock(Span<const GpuTaskId>(tasks, packetPlan.taskCount));
    lease.reset();
    releasePacketRecordingClaimWithinLock();
    return true;
}

b8 GpuTaskGraph::abandonPacketRecordingAbortWithoutCallbacks(const GpuCompiledGraph& compiledGraph, const GpuCompiledGraph::ReadView& planAccess, GpuPacketRecordingAbort& abort)const noexcept{
    if(!abort.valid())
        return false;

    GpuPacketRecordingLease lease;
    lease.m_packet = abort.m_packet;
    lease.m_planGeneration = abort.m_planGeneration;
    lease.m_recordingAttemptGeneration = abort.m_recordingAttemptGeneration;
    lease.m_claimGeneration = abort.m_claimGeneration;
    if(!abandonPacketRecordingWithoutCallbacks(compiledGraph, planAccess, abort.m_packet, lease))
        return false;
    abort.reset();
    return true;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

