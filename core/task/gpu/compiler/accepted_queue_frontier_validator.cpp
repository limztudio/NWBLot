// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "accepted_queue_frontier_validator.h"
#include "compiler_internal.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


Expected<void, GpuTaskGraphAnalysisDiagnostic> GpuAcceptedQueueFrontierValidator::Validate(const GpuTaskGraph::DeclarationReadView& graph, const Span<const usize> incomingOffsets, const Span<const GpuTaskDependencyEdge> edges)noexcept{
    using namespace GpuTaskGraphCompilerDetail;
    if(!CompilerGraphAccess::HasAcceptedQueueFrontierOrRecoveryTask(graph))
        return {};

    const usize taskCount = CompilerGraphAccess::TaskCount(graph);
    const u64 generation = CompilerGraphAccess::Generation(graph);
    for(usize taskIndex = 0u; taskIndex < taskCount; ++taskIndex){
        const GpuTaskGraphDetail::GpuTaskNode& task = CompilerGraphAccess::TaskNode(graph, taskIndex);
        const GpuTaskId taskId{ .generation = generation, .index = static_cast<u32>(taskIndex) };
        if(task.scheduling.isRecoverySubmission && !task.scheduling.joinsAcceptedQueueFrontier)
            return GraphValidationFailure(GpuTaskGraphAnalysisStatus::InvalidAcceptedQueueFrontierTask, taskId);
        if(!task.scheduling.joinsAcceptedQueueFrontier)
            continue;

        if(incomingOffsets[taskIndex] != incomingOffsets[taskIndex + 1u]){
            for(const GpuTaskDependencyEdge& edge : edges){
                if(edge.consumer == taskId){
                    return GraphValidationFailure(GpuTaskGraphAnalysisStatus::InvalidAcceptedQueueFrontierTask, taskId, edge.producer, edge.resource);
                }
            }
        }
        if(task.externalDependencyCount != 0u)
            return GraphValidationFailure(GpuTaskGraphAnalysisStatus::InvalidAcceptedQueueFrontierTask, taskId);

        const Span<const GpuTaskResourceUse> resourceUses = CompilerGraphAccess::TaskResourceUses(graph, task);
        for(const GpuTaskResourceUse& use : resourceUses){
            if(CompilerGraphAccess::ResourceNode(graph, use.resource.index).type != GpuGraphResourceType::HazardDomain){
                return GraphValidationFailure(GpuTaskGraphAnalysisStatus::InvalidAcceptedQueueFrontierTask, taskId, {}, use.resource);
            }
        }
    }
    return {};
}


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

