// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <core/task/gpu/types.h>

#include <global/gpu/handles.h>
#include <global/span.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class GpuTaskGraph;

namespace GpuTaskGraphInstanceTransformPatchLayout{
    enum Enum : u32{
        InstanceTrs = 0u,
        Affine3x4ObjectToWorld = 1u,
        Affine3x4WorldToObject = 2u
    };
};

struct GpuTaskGraphInstanceTransformPatchRequest{
    GpuGraphResourceId instanceBufferResource;
    GpuBuffer<Float4> instanceBuffer{};
    u32 instanceStrideFloat4 = 0u;
    u32 baseFloat4Offset = 0u;
    GpuTaskGraphInstanceTransformPatchLayout::Enum layout = GpuTaskGraphInstanceTransformPatchLayout::InstanceTrs;
};


interface IGpuTaskGraphInstanceTransformPatchContributor{
public:
    virtual ~IGpuTaskGraphInstanceTransformPatchContributor()noexcept = default;


public:
    virtual void attachUnifiedFrameGraphHost() = 0;
    virtual void detachUnifiedFrameGraphHost() = 0;
    [[nodiscard]] virtual b8 declarePreRenderSimulationTasks(GpuTaskGraph& graph) = 0;
    [[nodiscard]] virtual b8 prepareInstanceTransformPatches() = 0;
    [[nodiscard]] virtual b8 hasActiveInstanceTransformPatches()const = 0;
    [[nodiscard]] virtual u64 instanceTransformPatchMembershipSignature()const = 0;
    [[nodiscard]] virtual Expected<GpuTaskId> declareBatchInstanceTransformPatches(
        Span<const GpuTaskGraphInstanceTransformPatchRequest> requests,
        Span<const u32> packedEntityIds,
        Span<const u32> entityIdOffsets,
        Span<const u32> entityIdCounts,
        Name batchIdentityPrefix,
        GpuTaskId dependency,
        b8 mergeWithPrevious,
        b8 allowMergeAcrossConsumerFrontier,
        GpuTaskGraph& graph
    ) = 0;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

