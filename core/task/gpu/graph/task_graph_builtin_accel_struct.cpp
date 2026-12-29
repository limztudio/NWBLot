// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "task_graph.h"
#include <core/task/gpu/compiler/compiled_graph.h>
#include "task_graph_builtin_internal.h"

#include <core/graphics/backend_selection/backend.h>
#include <core/graphics/rhi/command.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_gpu_task_graph_builtin_accel_struct{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct BuildBlasPayload{
    RayTracingAccelStructHandle destination;
    GraphicsVector<RayTracingGeometryDesc> geometries;
    GraphicsVector<BufferHandle> retainedInputBuffers;
    RayTracingAccelStructBuildFlags::Mask buildFlags = RayTracingAccelStructBuildFlags::None;
    QueueSubmissionToken* acceptedToken = nullptr;


public:
    explicit BuildBlasPayload(GraphicsArena& arena)noexcept
        : geometries(arena)
        , retainedInputBuffers(arena)
    {}
};

struct BuildBlasTask : public GpuTaskGraphBuiltinDetail::SingletonTokenTaskBase<BuildBlasPayload>{
    [[nodiscard]] static b8 Record(const Payload& payload, const GpuTaskRecordContext& context, CommandList& commandList){
        FOUNDATION_ASSERT(payload.destination && !payload.geometries.empty());
        if(context.commandIrCapture)
            return false;
        commandList.endRenderPass();
        commandList.buildBottomLevelAccelStruct(payload.destination.get(), payload.geometries.data(), payload.geometries.size(), payload.buildFlags);
        return !commandList.commandRecordingFailed();
    }
};

struct BuildTlasPayload{
    RayTracingAccelStructHandle destination;
    BufferHandle instanceBuffer;
    u64 instanceBufferOffsetBytes = 0u;
    usize instanceCount = 0u;
    GraphicsVector<RayTracingInstanceDesc> instances;
    GraphicsVector<RayTracingAccelStructHandle> retainedBlases;
    RayTracingAccelStructBuildFlags::Mask buildFlags = RayTracingAccelStructBuildFlags::None;
    QueueSubmissionToken* acceptedToken = nullptr;


public:
    explicit BuildTlasPayload(GraphicsArena& arena)noexcept
        : instances(arena)
        , retainedBlases(arena)
    {}
};

struct BuildTlasTask : public GpuTaskGraphBuiltinDetail::SingletonTokenTaskBase<BuildTlasPayload>{
    [[nodiscard]] static b8 Record(const Payload& payload, const GpuTaskRecordContext& context, CommandList& commandList){
        FOUNDATION_ASSERT(payload.destination && payload.instanceCount != 0u);
        if(context.commandIrCapture)
            return false;
        commandList.endRenderPass();
        if(payload.instanceBuffer)
            commandList.buildTopLevelAccelStructFromBuffer(payload.destination.get(), payload.instanceBuffer.get(), payload.instanceBufferOffsetBytes, payload.instanceCount, payload.retainedBlases, payload.buildFlags);
        else
            commandList.buildTopLevelAccelStruct(payload.destination.get(), payload.instances.data(), payload.instanceCount, payload.buildFlags);
        return !commandList.commandRecordingFailed();
    }
};

static void RetainBufferHandleUnique(GraphicsVector<BufferHandle>& retained, Buffer* const buffer){
    if(!buffer)
        return;
    for(const BufferHandle& existing : retained){
        if(existing.get() == buffer)
            return;
    }
    retained.push_back(BufferHandle(buffer));
}

static void RetainAccelStructHandleUnique(GraphicsVector<RayTracingAccelStructHandle>& retained, RayTracingAccelStruct* const accelStruct){
    if(!accelStruct)
        return;
    for(const RayTracingAccelStructHandle& existing : retained){
        if(existing.get() == accelStruct)
            return;
    }
    retained.push_back(RayTracingAccelStructHandle(accelStruct));
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


Expected<GpuTaskId> GpuTaskGraph::addBuildBlasTask(const GpuTaskDesc& desc, const GpuBuildBlasTaskDesc& buildDesc){
    if(buildDesc.acceptedToken)
        *buildDesc.acceptedToken = {};

    DeclarationMutationScope mutation(*this);
    if(!mutation.valid())
        return MakeUnexpected(Failure{});

    if(
        !validResource(buildDesc.destination)
        || !buildDesc.geometries
        || buildDesc.geometryCount == 0u
        || buildDesc.geometryCount > Limit<u32>::s_Max
        || (buildDesc.geometryInputBufferCount != 0u && !buildDesc.geometryInputBuffers)
    )
        return MakeUnexpected(Failure{});

    const GpuGraphResourceNode& destNode = m_resources[buildDesc.destination.index];
    if(destNode.type != GpuGraphResourceType::AccelStruct || !destNode.accelStruct)
        return MakeUnexpected(Failure{});

    const RayTracingAccelStructDesc& asDesc = destNode.accelStruct->getDescription();
    const b8 performUpdate = (buildDesc.buildFlags & RayTracingAccelStructBuildFlags::PerformUpdate) != 0u;
    if(asDesc.isTopLevel)
        return MakeUnexpected(Failure{});
    if(performUpdate && (!(buildDesc.buildFlags & RayTracingAccelStructBuildFlags::AllowUpdate) || !(asDesc.buildFlags & RayTracingAccelStructBuildFlags::AllowUpdate)))
        return MakeUnexpected(Failure{});

    using BuildTask = __hidden_gpu_task_graph_builtin_accel_struct::BuildBlasTask;
    BuildTask::Payload* const payloadObject = NewArenaObject<BuildTask::Payload>(m_arena, m_arena);
    if(!payloadObject)
        return MakeUnexpected(Failure{});
    ProvisionalPayloadOwner<BuildTask::Payload> payload(m_arena, payloadObject);
    payload->destination = destNode.accelStruct;
    payload->buildFlags = buildDesc.buildFlags;
    payload->acceptedToken = buildDesc.acceptedToken;
    payload->geometries.assign(buildDesc.geometries, buildDesc.geometries + buildDesc.geometryCount);

    GraphicsVector<GpuTaskResourceUse> resourceUses(m_arena);
    const usize extraUses = 1u + payload->geometries.size() * 2u + buildDesc.geometryInputBufferCount;
    if(!GpuTaskGraphBuiltinDetail::MergeCallerTaskResourceUses(resourceUses, desc, extraUses))
        return rejectInvalidBuiltinPayload<BuildTask>(payload);

    if(!GpuTaskGraphBuiltinDetail::MergeBuiltinResourceUse(resourceUses, GpuTaskResourceUse{
        .resource = buildDesc.destination,
        .range = {},
        .requiredState = ResourceStates::AccelStructWrite,
        .access = performUpdate ? GpuTaskResourceAccess::ReadWrite : GpuTaskResourceAccess::Write,
    }))
        return rejectInvalidBuiltinPayload<BuildTask>(payload);

    const auto addInputBufferPtr = [&](Buffer* const buffer) -> b8{
        if(!buffer)
            return true;
        __hidden_gpu_task_graph_builtin_accel_struct::RetainBufferHandleUnique(payload->retainedInputBuffers, buffer);
        const GpuGraphResourceId bufRes = findImportedBufferResource(buffer);
        if(!bufRes.valid())
            return true;
        return GpuTaskGraphBuiltinDetail::MergeBuiltinResourceUse(resourceUses, GpuTaskResourceUse{
            .resource = bufRes,
            .range = {},
            .requiredState = ResourceStates::AccelStructBuildInput,
            .access = GpuTaskResourceAccess::Read,
        });
    };

    for(const RayTracingGeometryDesc& geom : payload->geometries){
        b8 inputOk = true;
        switch(geom.geometryType){
        case RayTracingGeometryType::Triangles:
            inputOk = addInputBufferPtr(geom.geometryData.triangles.vertexBuffer) && addInputBufferPtr(geom.geometryData.triangles.indexBuffer);
            break;
        case RayTracingGeometryType::AABBs:
            inputOk = addInputBufferPtr(geom.geometryData.aabbs.buffer);
            break;
        case RayTracingGeometryType::Spheres:
            inputOk = addInputBufferPtr(geom.geometryData.spheres.vertexBuffer) && addInputBufferPtr(geom.geometryData.spheres.indexBuffer);
            break;
        case RayTracingGeometryType::Lss:
            inputOk = addInputBufferPtr(geom.geometryData.lss.vertexBuffer) && addInputBufferPtr(geom.geometryData.lss.indexBuffer);
            break;
        default:
            inputOk = false;
            break;
        }
        if(!inputOk)
            return rejectInvalidBuiltinPayload<BuildTask>(payload);
    }

    for(usize idx = 0u; idx < buildDesc.geometryInputBufferCount; ++idx){
        const GpuGraphResourceId bufRes = buildDesc.geometryInputBuffers[idx];
        if(!validResource(bufRes))
            return rejectInvalidBuiltinPayload<BuildTask>(payload);
        const GpuGraphResourceNode& bufNode = m_resources[bufRes.index];
        if(bufNode.type != GpuGraphResourceType::Buffer || !bufNode.buffer)
            return rejectInvalidBuiltinPayload<BuildTask>(payload);
        __hidden_gpu_task_graph_builtin_accel_struct::RetainBufferHandleUnique(payload->retainedInputBuffers, bufNode.buffer.get());
        if(!GpuTaskGraphBuiltinDetail::MergeBuiltinResourceUse(resourceUses, GpuTaskResourceUse{
            .resource = bufRes,
            .range = {},
            .requiredState = ResourceStates::AccelStructBuildInput,
            .access = GpuTaskResourceAccess::Read,
        }))
            return rejectInvalidBuiltinPayload<BuildTask>(payload);
    }

    GpuTaskDesc resolvedDesc = desc;
    resolvedDesc.setResourceUses(resourceUses);
    return appendBuiltinTaskWithinMutation<BuildTask>(payload, resolvedDesc, mutation, GpuTaskCommandRequirements{ .requiredCapabilities = GpuQueueCapability::Compute });
}

Expected<GpuTaskId> GpuTaskGraph::addBuildTlasTask(const GpuTaskDesc& desc, const GpuBuildTlasTaskDesc& buildDesc){
    if(buildDesc.acceptedToken)
        *buildDesc.acceptedToken = {};

    DeclarationMutationScope mutation(*this);
    if(!mutation.valid())
        return MakeUnexpected(Failure{});

    const b8 hasCpuInstances = buildDesc.instances != nullptr;
    const b8 hasGpuBuffer = buildDesc.instanceBuffer.valid();
    if(
        !validResource(buildDesc.destination)
        || buildDesc.instanceCount == 0u
        || buildDesc.instanceCount > Limit<u32>::s_Max
        || hasCpuInstances == hasGpuBuffer
        || (buildDesc.referencedBlasCount != 0u && !buildDesc.referencedBlases)
    )
        return MakeUnexpected(Failure{});

    const GpuGraphResourceNode& destNode = m_resources[buildDesc.destination.index];
    if(destNode.type != GpuGraphResourceType::AccelStruct || !destNode.accelStruct)
        return MakeUnexpected(Failure{});

    const RayTracingAccelStructDesc& asDesc = destNode.accelStruct->getDescription();
    const b8 performUpdate = (buildDesc.buildFlags & RayTracingAccelStructBuildFlags::PerformUpdate) != 0u;
    if(!asDesc.isTopLevel)
        return MakeUnexpected(Failure{});
    if(performUpdate && (!(buildDesc.buildFlags & RayTracingAccelStructBuildFlags::AllowUpdate) || !(asDesc.buildFlags & RayTracingAccelStructBuildFlags::AllowUpdate)))
        return MakeUnexpected(Failure{});

    using BuildTask = __hidden_gpu_task_graph_builtin_accel_struct::BuildTlasTask;
    BuildTask::Payload* const payloadObject = NewArenaObject<BuildTask::Payload>(m_arena, m_arena);
    if(!payloadObject)
        return MakeUnexpected(Failure{});
    ProvisionalPayloadOwner<BuildTask::Payload> payload(m_arena, payloadObject);
    payload->destination = destNode.accelStruct;
    payload->instanceCount = buildDesc.instanceCount;
    payload->instanceBufferOffsetBytes = buildDesc.instanceBufferOffsetBytes;
    payload->buildFlags = buildDesc.buildFlags;
    payload->acceptedToken = buildDesc.acceptedToken;

    GraphicsVector<GpuTaskResourceUse> resourceUses(m_arena);
    const usize extraUses = 1u + (hasCpuInstances ? buildDesc.instanceCount : 1u) + buildDesc.referencedBlasCount;
    if(!GpuTaskGraphBuiltinDetail::MergeCallerTaskResourceUses(resourceUses, desc, extraUses))
        return rejectInvalidBuiltinPayload<BuildTask>(payload);

    if(!GpuTaskGraphBuiltinDetail::MergeBuiltinResourceUse(resourceUses, GpuTaskResourceUse{
        .resource = buildDesc.destination,
        .range = {},
        .requiredState = ResourceStates::AccelStructWrite,
        .access = performUpdate ? GpuTaskResourceAccess::ReadWrite : GpuTaskResourceAccess::Write,
    }))
        return rejectInvalidBuiltinPayload<BuildTask>(payload);

    if(hasGpuBuffer){
        if(!validResource(buildDesc.instanceBuffer))
            return rejectInvalidBuiltinPayload<BuildTask>(payload);
        const GpuGraphResourceNode& bufNode = m_resources[buildDesc.instanceBuffer.index];
        if(bufNode.type != GpuGraphResourceType::Buffer || !bufNode.buffer)
            return rejectInvalidBuiltinPayload<BuildTask>(payload);
        const BufferDesc& bufDesc = bufNode.buffer->getCreationDescription();
        if(!bufDesc.isAccelStructBuildInput || (buildDesc.instanceBufferOffsetBytes & 15u) != 0u || buildDesc.instanceCount > Limit<u64>::s_Max / sizeof(RayTracingPackedInstance))
            return rejectInvalidBuiltinPayload<BuildTask>(payload);
        const u64 instanceBytes = static_cast<u64>(buildDesc.instanceCount) * sizeof(RayTracingPackedInstance);
        if(buildDesc.instanceBufferOffsetBytes > bufDesc.byteSize || instanceBytes > bufDesc.byteSize - buildDesc.instanceBufferOffsetBytes)
            return rejectInvalidBuiltinPayload<BuildTask>(payload);

        payload->instanceBuffer = bufNode.buffer;
        if(!GpuTaskGraphBuiltinDetail::MergeBuiltinResourceUse(resourceUses, GpuTaskResourceUse{
            .resource = buildDesc.instanceBuffer,
            .range = GpuTaskResourceRange{ .bufferRange = BufferRange(buildDesc.instanceBufferOffsetBytes, instanceBytes) },
            .requiredState = ResourceStates::AccelStructBuildInput,
            .access = GpuTaskResourceAccess::Read,
        }))
            return rejectInvalidBuiltinPayload<BuildTask>(payload);
    }
    else{
        payload->instances.assign(buildDesc.instances, buildDesc.instances + buildDesc.instanceCount);
        for(const RayTracingInstanceDesc& instance : payload->instances){
            if(!instance.bottomLevelAS)
                continue;
            __hidden_gpu_task_graph_builtin_accel_struct::RetainAccelStructHandleUnique(payload->retainedBlases, instance.bottomLevelAS);
            const GpuGraphResourceId blasRes = findImportedAccelStructResource(instance.bottomLevelAS);
            if(blasRes.valid()){
                if(!GpuTaskGraphBuiltinDetail::MergeBuiltinResourceUse(resourceUses, GpuTaskResourceUse{
                    .resource = blasRes,
                    .range = {},
                    .requiredState = ResourceStates::AccelStructRead,
                    .access = GpuTaskResourceAccess::Read,
                }))
                    return rejectInvalidBuiltinPayload<BuildTask>(payload);
            }
        }
    }

    for(usize idx = 0u; idx < buildDesc.referencedBlasCount; ++idx){
        const GpuGraphResourceId blasRes = buildDesc.referencedBlases[idx];
        if(!validResource(blasRes))
            return rejectInvalidBuiltinPayload<BuildTask>(payload);
        const GpuGraphResourceNode& blasNode = m_resources[blasRes.index];
        if(blasNode.type != GpuGraphResourceType::AccelStruct || !blasNode.accelStruct || blasNode.accelStruct->getDescription().isTopLevel)
            return rejectInvalidBuiltinPayload<BuildTask>(payload);
        __hidden_gpu_task_graph_builtin_accel_struct::RetainAccelStructHandleUnique(payload->retainedBlases, blasNode.accelStruct.get());
        if(!GpuTaskGraphBuiltinDetail::MergeBuiltinResourceUse(resourceUses, GpuTaskResourceUse{
            .resource = blasRes,
            .range = {},
            .requiredState = ResourceStates::AccelStructRead,
            .access = GpuTaskResourceAccess::Read,
        }))
            return rejectInvalidBuiltinPayload<BuildTask>(payload);
    }

    GpuTaskDesc resolvedDesc = desc;
    resolvedDesc.setResourceUses(resourceUses);
    return appendBuiltinTaskWithinMutation<BuildTask>(payload, resolvedDesc, mutation, GpuTaskCommandRequirements{ .requiredCapabilities = GpuQueueCapability::Compute });
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

