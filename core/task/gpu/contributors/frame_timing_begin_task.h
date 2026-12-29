// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <core/task/gpu/graph/task_graph.h>

#include <core/common/log.h>
#include <core/graphics/timing/gpu_timing.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct FrameTimingBeginGraphTask{
    static constexpr GpuTaskCommandRequirements s_CommandRequirements = { GpuQueueCapability::Graphics, true };

    struct Payload{
        GpuTimingFrameTransaction& frameTimingTransaction;
        Device& device;
        GpuTimingScopeDefinition scopeDefinition;
    };


public:
    [[nodiscard]] static b8 Record(const Payload& payload, [[maybe_unused]] const GpuTaskRecordContext& context, CommandList& commandList){
        return payload.frameTimingTransaction.begin(payload.device, commandList, payload.scopeDefinition);
    }

    static void Accepted(Payload& payload, const QueueSubmissionToken& token){
        if(!payload.frameTimingTransaction.confirmBeginSubmission(token)){
            NWB_LOGGER_WARNING(FOUNDATION_TEXT("GPU task graph: failed to confirm accepted frame timing begin; discarding timing reservation"));
            payload.frameTimingTransaction.discard();
        }
    }
};


inline Expected<GpuTaskId> AddFrameTimingBeginTask(
    const GpuTaskDesc& desc, const GpuTimingScopeDefinition& scope, GpuTaskGraph& graph, GpuTimingFrameTransaction& transaction, Device& device
){
    return graph.addTask<FrameTimingBeginGraphTask>(desc, { transaction, device, scope });
}


struct FrameTimingEndGraphTask{
    static constexpr GpuTaskCommandRequirements s_CommandRequirements = { GpuQueueCapability::None, true };

    struct Payload{
        GpuTimingFrameTransaction& frameTimingTransaction;
    };


public:
    [[nodiscard]] static b8 Record(const Payload& payload, [[maybe_unused]] const GpuTaskRecordContext& context, CommandList& commandList){
        return payload.frameTimingTransaction.recordEnd(commandList);
    }
};


inline Expected<GpuTaskId> AddFrameTimingEndTask(
    const GpuTaskDesc& desc, GpuTaskGraph& graph, GpuTimingFrameTransaction& transaction
){
    return graph.addTask<FrameTimingEndGraphTask>(desc, { transaction });
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

