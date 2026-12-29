// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "task_graph.h"
#include <core/task/gpu/compiler/compiled_graph.h>
#include "task_graph_builtin_internal.h"

#include <core/task/gpu/capture/command_ir.h>
#include <core/task/gpu/capture/command_ir_raster.h>
#include <core/graphics/backend_selection/backend.h>
#include <core/graphics/rhi/command.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_gpu_task_graph_builtin_passes{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] static b8 ValidateAndPopulatePassAccelStructHandles(
    const GpuDescriptorHeap* const heap,
    const Span<const GpuDescriptorHandle> src,
    Array<GpuDescriptorHandle, s_MaxBoundAccelStructHandles>& dst,
    u32& outCount
)noexcept{
    outCount = 0u;
    if(heap && !heap->isInitialized())
        return false;
    if(!CopyUniqueAccelStructHandles(src, dst, outCount))
        return false;
    if(outCount != 0u && (!heap || !heap->hasAccelStructLayout()))
        return false;
    return true;
}

struct ComputePassPayload{
    GpuGraphPipelineId pipelineId;
    ComputePipelineHandle pipeline;
    GpuDescriptorHeap* descriptorHeap = nullptr;
    Array<GpuDescriptorHandle, s_MaxBoundAccelStructHandles> accelStructHandles{};
    u32 accelStructCount = 0u;
    Array<u8, s_MaxPushConstantSize> pushConstants{};
    u32 pushConstantsSizeBytes = 0u;
    u32 groupsX = 0u;
    u32 groupsY = 1u;
    u32 groupsZ = 1u;
    GpuGraphResourceId indirectResource;
    BufferHandle indirectBuffer;
    u32 indirectOffsetBytes = 0u;
    QueueSubmissionToken* acceptedToken = nullptr;
};

struct ComputePassTask : public GpuTaskGraphBuiltinDetail::SingletonTokenTaskBase<ComputePassPayload>{
    [[nodiscard]] static b8 Record(const Payload& payload, const GpuTaskRecordContext& context, CommandList& commandList){
        FOUNDATION_ASSERT(payload.pipeline);
        if(context.commandIrCapture){
            GpuCommandIrComputeStateDesc irState;
            irState.pipeline = payload.pipelineId;
            irState.pipelineOwner = payload.pipeline;
            irState.indirectResource = payload.indirectResource;
            irState.indirectBuffer = payload.indirectBuffer;
            if(!context.commandIrCapture->captureSetComputeState(context.task, context.packet, context.queue, irState))
                return false;
            if(payload.descriptorHeap && !context.commandIrCapture->captureBindComputeHeap(*payload.descriptorHeap, context.task, context.packet, context.queue, payload.pipelineId, payload.pipeline, Span<const GpuDescriptorHandle>{ payload.accelStructHandles.data(), payload.accelStructCount }))
                return false;
            if(payload.pushConstantsSizeBytes != 0u && !context.commandIrCapture->capturePushConstants(context.task, context.packet, context.queue, BinaryByteView{ payload.pushConstants.data(), payload.pushConstantsSizeBytes }))
                return false;
            const b8 dispatchCaptured = payload.indirectBuffer
                ? context.commandIrCapture->captureDispatchIndirect(context.task, context.packet, context.queue, payload.indirectOffsetBytes)
                : context.commandIrCapture->captureDispatch(context.task, context.packet, context.queue, payload.groupsX, payload.groupsY, payload.groupsZ);
            if(!dispatchCaptured)
                return false;
        }

        commandList.endRenderPass();
        ComputeState state;
        state.setPipeline(payload.pipeline.get());
        if(payload.indirectBuffer)
            state.setIndirectParams(payload.indirectBuffer.get());
        commandList.setComputeState(state);
        if(payload.descriptorHeap)
            payload.descriptorHeap->bindCompute(commandList, *payload.pipeline, Span<const GpuDescriptorHandle>{ payload.accelStructHandles.data(), payload.accelStructCount });
        if(payload.pushConstantsSizeBytes != 0u)
            commandList.setPushConstants(payload.pushConstants.data(), payload.pushConstantsSizeBytes);
        if(payload.indirectBuffer)
            commandList.dispatchIndirect(payload.indirectOffsetBytes);
        else
            commandList.dispatch(payload.groupsX, payload.groupsY, payload.groupsZ);
        return !commandList.commandRecordingFailed();
    }
};

struct RasterPassPayloadBase{
    FramebufferHandle framebuffer;
    GpuDescriptorHeap* descriptorHeap = nullptr;
    Array<GpuDescriptorHandle, s_MaxBoundAccelStructHandles> accelStructHandles{};
    u32 accelStructCount = 0u;
    ViewportState viewport;
    Color blendConstantColor{};
    u8 dynamicStencilRefValue = 0u;
    b8 endRenderPassAfterDraw = true;
    Array<u8, s_MaxPushConstantSize> pushConstants{};
    u32 pushConstantsSizeBytes = 0u;
    BufferHandle indirectBuffer;
    u32 indirectOffsetBytes = 0u;
    u32 indirectDrawCount = 1u;
    QueueSubmissionToken* acceptedToken = nullptr;
};

template<typename PayloadT, typename PassDescT>
[[nodiscard]] static b8 PopulateRasterPassPayloadCommon(PayloadT& payload, const PassDescT& passDesc){
    payload.framebuffer = passDesc.framebuffer;
    payload.descriptorHeap = passDesc.descriptorHeap;
    if(!ValidateAndPopulatePassAccelStructHandles(passDesc.descriptorHeap, passDesc.accelStructHandles, payload.accelStructHandles, payload.accelStructCount))
        return false;
    payload.viewport = passDesc.viewport;
    if(payload.viewport.viewports.empty())
        payload.viewport.addViewportAndScissorRect(passDesc.framebuffer->getFramebufferInfo().getViewport());
    payload.blendConstantColor = passDesc.blendConstantColor;
    payload.dynamicStencilRefValue = passDesc.dynamicStencilRefValue;
    payload.endRenderPassAfterDraw = passDesc.endRenderPassAfterDraw;
    payload.acceptedToken = passDesc.acceptedToken;
    return GpuTaskGraphBuiltinDetail::ValidateAndCopyPushConstants(passDesc.pushConstantsData, passDesc.pushConstantsSizeBytes, payload.pushConstants, payload.pushConstantsSizeBytes);
}

struct GraphicsVertexBufferEntry{
    GpuGraphResourceId resource;
    BufferHandle buffer;
    u32 slot = 0u;
    u64 offset = 0u;
};

struct GraphicsPassPayload : RasterPassPayloadBase{
    GpuGraphPipelineId pipelineId;
    GraphicsPipelineHandle pipeline;
    GpuGraphResourceId colorAttachmentResource;
    GraphicsVector<GraphicsVertexBufferEntry> vertexBuffers;
    GpuGraphResourceId indexResource;
    BufferHandle indexBuffer;
    Format::Enum indexFormat = Format::UNKNOWN;
    u32 indexOffset = 0u;
    GpuGraphicsDrawMode::Enum drawMode = GpuGraphicsDrawMode::Draw;
    DrawArguments drawArguments;


public:
    explicit GraphicsPassPayload(GraphicsArena& arena)noexcept
        : vertexBuffers(arena)
    {}
};

struct GraphicsPassTask : public GpuTaskGraphBuiltinDetail::SingletonTokenTaskBase<GraphicsPassPayload>{
    [[nodiscard]] static b8 Record(const Payload& payload, const GpuTaskRecordContext& context, CommandList& commandList){
        FOUNDATION_ASSERT(payload.pipeline && payload.framebuffer);
        if(context.commandIrCapture){
            if(
                payload.descriptorHeap != nullptr
                || !payload.colorAttachmentResource.valid()
                || payload.viewport.viewports.empty()
                || (payload.drawMode != GpuGraphicsDrawMode::Draw && payload.drawMode != GpuGraphicsDrawMode::DrawIndexed)
            )
                return false;

            GpuCommandIrRasterStateDesc irState;
            irState.pipeline = payload.pipelineId;
            irState.pipelineOwner = payload.pipeline;
            irState.colorAttachment = payload.colorAttachmentResource;
            irState.framebufferOwner = payload.framebuffer;
            irState.viewport = payload.viewport.viewports[0u];
            if(!payload.viewport.scissorRects.empty()){
                irState.hasScissor = true;
                irState.scissor = payload.viewport.scissorRects[0u];
            }
            irState.blendConstantColor = payload.blendConstantColor;
            for(const GraphicsVertexBufferEntry& vb : payload.vertexBuffers){
                if(!vb.resource.valid())
                    return false;
                irState.vertexBuffers.push_back(GpuCommandIrRasterVertexOwner{
                    .resource = vb.resource,
                    .buffer = vb.buffer,
                    .slot = vb.slot,
                    .offset = vb.offset,
                });
            }
            irState.indexResource = payload.indexResource;
            irState.indexBuffer = payload.indexBuffer;
            irState.indexOffset = payload.indexOffset;
            irState.indexFormat = payload.indexFormat;
            irState.dynamicStencilRefValue = payload.dynamicStencilRefValue;

            if(!context.commandIrCapture->captureSetGraphicsState(context.task, context.packet, context.queue, irState))
                return false;
            if(payload.pushConstantsSizeBytes != 0u && !context.commandIrCapture->capturePushConstants(context.task, context.packet, context.queue, BinaryByteView{ payload.pushConstants.data(), payload.pushConstantsSizeBytes }))
                return false;
            if(!context.commandIrCapture->captureDraw(context.task, context.packet, context.queue, payload.drawArguments, payload.drawMode == GpuGraphicsDrawMode::DrawIndexed))
                return false;
            if(payload.endRenderPassAfterDraw && !context.commandIrCapture->captureEndRenderPass(context.task, context.packet, context.queue))
                return false;
        }

        GraphicsState state;
        state.setPipeline(payload.pipeline.get())
            .setFramebuffer(payload.framebuffer.get())
            .setViewport(payload.viewport)
            .setBlendConstantColor(payload.blendConstantColor)
            .setDynamicStencilRefValue(payload.dynamicStencilRefValue);
        for(const GraphicsVertexBufferEntry& vb : payload.vertexBuffers)
            state.addVertexBuffer(VertexBufferBinding{ .buffer = vb.buffer.get(), .offset = vb.offset, .slot = vb.slot });
        if(payload.indexBuffer)
            state.setIndexBuffer(IndexBufferBinding{ .buffer = payload.indexBuffer.get(), .offset = payload.indexOffset, .format = payload.indexFormat });
        if(payload.indirectBuffer)
            state.setIndirectParams(payload.indirectBuffer.get());

        commandList.setGraphicsState(state);
        if(payload.descriptorHeap)
            payload.descriptorHeap->bindGraphics(commandList, *payload.pipeline, Span<const GpuDescriptorHandle>{ payload.accelStructHandles.data(), payload.accelStructCount });
        if(payload.pushConstantsSizeBytes != 0u)
            commandList.setPushConstants(payload.pushConstants.data(), payload.pushConstantsSizeBytes);

        switch(payload.drawMode){
        case GpuGraphicsDrawMode::Draw:
            commandList.draw(payload.drawArguments);
            break;
        case GpuGraphicsDrawMode::DrawIndexed:
            commandList.drawIndexed(payload.drawArguments);
            break;
        case GpuGraphicsDrawMode::DrawIndirect:
            commandList.drawIndirect(payload.indirectOffsetBytes, payload.indirectDrawCount);
            break;
        case GpuGraphicsDrawMode::DrawIndexedIndirect:
            commandList.drawIndexedIndirect(payload.indirectOffsetBytes, payload.indirectDrawCount);
            break;
        default:
            return false;
        }
        if(payload.endRenderPassAfterDraw)
            commandList.endRenderPass();
        return !commandList.commandRecordingFailed();
    }
};

struct MeshletPassPayload : RasterPassPayloadBase{
    u32 groupsX = 0u;
    u32 groupsY = 1u;
    u32 groupsZ = 1u;
    MeshletPipelineHandle pipeline;
};

struct MeshletPassTask : public GpuTaskGraphBuiltinDetail::SingletonTokenTaskBase<MeshletPassPayload>{
    [[nodiscard]] static b8 Record(const Payload& payload, const GpuTaskRecordContext& context, CommandList& commandList){
        FOUNDATION_ASSERT(payload.pipeline && payload.framebuffer);
        if(context.commandIrCapture)
            return false;

        MeshletState state;
        state.setPipeline(payload.pipeline.get())
            .setFramebuffer(payload.framebuffer.get())
            .setViewport(payload.viewport)
            .setBlendConstantColor(payload.blendConstantColor)
            .setDynamicStencilRefValue(payload.dynamicStencilRefValue);
        if(payload.indirectBuffer)
            state.setIndirectParams(payload.indirectBuffer.get());

        commandList.setMeshletState(state);
        if(payload.descriptorHeap)
            payload.descriptorHeap->bindGraphics(commandList, *payload.pipeline, Span<const GpuDescriptorHandle>{ payload.accelStructHandles.data(), payload.accelStructCount });
        if(payload.pushConstantsSizeBytes != 0u)
            commandList.setPushConstants(payload.pushConstants.data(), payload.pushConstantsSizeBytes);
        if(payload.indirectBuffer)
            commandList.dispatchMeshIndirect(payload.indirectOffsetBytes, payload.indirectDrawCount);
        else
            commandList.dispatchMesh(payload.groupsX, payload.groupsY, payload.groupsZ);
        if(payload.endRenderPassAfterDraw)
            commandList.endRenderPass();
        return !commandList.commandRecordingFailed();
    }
};

struct RayTracingPassPayload{
    RayTracingShaderTableHandle shaderTable;
    GpuDescriptorHeap* descriptorHeap = nullptr;
    Array<GpuDescriptorHandle, s_MaxBoundAccelStructHandles> accelStructHandles{};
    u32 accelStructCount = 0u;
    Array<u8, s_MaxPushConstantSize> pushConstants{};
    u32 pushConstantsSizeBytes = 0u;
    RayTracingDispatchRaysArguments dispatchArguments;
    QueueSubmissionToken* acceptedToken = nullptr;
};

struct RayTracingPassTask : public GpuTaskGraphBuiltinDetail::SingletonTokenTaskBase<RayTracingPassPayload>{
    [[nodiscard]] static b8 Record(const Payload& payload, const GpuTaskRecordContext& context, CommandList& commandList){
        FOUNDATION_ASSERT(payload.shaderTable);
        if(context.commandIrCapture)
            return false;

        commandList.endRenderPass();
        RayTracingState state;
        state.setShaderTable(payload.shaderTable.get());
        commandList.setRayTracingState(state);
        if(payload.descriptorHeap)
            payload.descriptorHeap->bindRayTracing(commandList, payload.shaderTable->getPipeline(), Span<const GpuDescriptorHandle>{ payload.accelStructHandles.data(), payload.accelStructCount });
        if(payload.pushConstantsSizeBytes != 0u)
            commandList.setPushConstants(payload.pushConstants.data(), payload.pushConstantsSizeBytes);
        commandList.dispatchRays(payload.dispatchArguments);
        return !commandList.commandRecordingFailed();
    }
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


GpuGraphicsPassTaskDesc::GpuGraphicsPassTaskDesc(const GpuGraphicsPassTaskDesc&) = default;
GpuGraphicsPassTaskDesc::GpuGraphicsPassTaskDesc(GpuGraphicsPassTaskDesc&&)noexcept = default;
GpuGraphicsPassTaskDesc::~GpuGraphicsPassTaskDesc()noexcept = default;
GpuGraphicsPassTaskDesc& GpuGraphicsPassTaskDesc::operator=(const GpuGraphicsPassTaskDesc&) = default;
GpuGraphicsPassTaskDesc& GpuGraphicsPassTaskDesc::operator=(GpuGraphicsPassTaskDesc&&)noexcept = default;

GpuGraphicsPassTaskDesc& GpuGraphicsPassTaskDesc::setFramebuffer(const FramebufferHandle& value)noexcept{
    framebuffer = value;
    return *this;
}

GpuMeshletPassTaskDesc::GpuMeshletPassTaskDesc(const GpuMeshletPassTaskDesc&) = default;
GpuMeshletPassTaskDesc::GpuMeshletPassTaskDesc(GpuMeshletPassTaskDesc&&)noexcept = default;
GpuMeshletPassTaskDesc::~GpuMeshletPassTaskDesc()noexcept = default;
GpuMeshletPassTaskDesc& GpuMeshletPassTaskDesc::operator=(const GpuMeshletPassTaskDesc&) = default;
GpuMeshletPassTaskDesc& GpuMeshletPassTaskDesc::operator=(GpuMeshletPassTaskDesc&&)noexcept = default;

GpuMeshletPassTaskDesc& GpuMeshletPassTaskDesc::setFramebuffer(const FramebufferHandle& value)noexcept{
    framebuffer = value;
    return *this;
}

GpuRayTracingPassTaskDesc::GpuRayTracingPassTaskDesc(const GpuRayTracingPassTaskDesc&) = default;
GpuRayTracingPassTaskDesc::GpuRayTracingPassTaskDesc(GpuRayTracingPassTaskDesc&&)noexcept = default;
GpuRayTracingPassTaskDesc::~GpuRayTracingPassTaskDesc()noexcept = default;
GpuRayTracingPassTaskDesc& GpuRayTracingPassTaskDesc::operator=(const GpuRayTracingPassTaskDesc&) = default;
GpuRayTracingPassTaskDesc& GpuRayTracingPassTaskDesc::operator=(GpuRayTracingPassTaskDesc&&)noexcept = default;

GpuRayTracingPassTaskDesc& GpuRayTracingPassTaskDesc::setShaderTable(const RayTracingShaderTableHandle& value)noexcept{
    shaderTable = value;
    return *this;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


Expected<GpuTaskId> GpuTaskGraph::addComputePassTask(const GpuTaskDesc& desc, const GpuComputePassTaskDesc& passDesc){
    if(passDesc.acceptedToken)
        *passDesc.acceptedToken = {};

    DeclarationMutationScope mutation(*this);
    if(!mutation.valid())
        return MakeUnexpected(Failure{});

    ComputePipeline* const pipelinePtr = computePipelineFor(passDesc.pipeline);
    if(!pipelinePtr)
        return MakeUnexpected(Failure{});

    const b8 useIndirect = passDesc.indirectParams.valid();
    if(!useIndirect && (passDesc.groupsX == 0u || passDesc.groupsY == 0u || passDesc.groupsZ == 0u))
        return MakeUnexpected(Failure{});

    using PassTask = __hidden_gpu_task_graph_builtin_passes::ComputePassTask;
    PassTask::Payload* const payloadObject = NewArenaObject<PassTask::Payload>(m_arena);
    if(!payloadObject)
        return MakeUnexpected(Failure{});
    ProvisionalPayloadOwner<PassTask::Payload> payload(m_arena, payloadObject);
    payload->pipelineId = passDesc.pipeline;
    payload->pipeline = ComputePipelineHandle(pipelinePtr);
    payload->descriptorHeap = passDesc.descriptorHeap;
    if(!__hidden_gpu_task_graph_builtin_passes::ValidateAndPopulatePassAccelStructHandles(passDesc.descriptorHeap, passDesc.accelStructHandles, payload->accelStructHandles, payload->accelStructCount))
        return rejectInvalidBuiltinPayload<PassTask>(payload);
    payload->groupsX = passDesc.groupsX;
    payload->groupsY = passDesc.groupsY;
    payload->groupsZ = passDesc.groupsZ;
    payload->acceptedToken = passDesc.acceptedToken;

    if(!GpuTaskGraphBuiltinDetail::ValidateAndCopyPushConstants(passDesc.pushConstantsData, passDesc.pushConstantsSizeBytes, payload->pushConstants, payload->pushConstantsSizeBytes))
        return rejectInvalidBuiltinPayload<PassTask>(payload);

    GraphicsVector<GpuTaskResourceUse> resourceUses(m_arena);
    if(!GpuTaskGraphBuiltinDetail::MergeCallerTaskResourceUses(resourceUses, desc, useIndirect ? 1u : 0u))
        return rejectInvalidBuiltinPayload<PassTask>(payload);

    if(useIndirect){
        if(!bindBuiltinIndirectBuffer(passDesc.indirectParams, passDesc.indirectOffsetBytes, sizeof(DispatchIndirectArguments), 1u, payload->indirectBuffer, payload->indirectOffsetBytes, resourceUses))
            return rejectInvalidBuiltinPayload<PassTask>(payload);
        payload->indirectResource = passDesc.indirectParams;
    }

    GpuTaskDesc resolvedDesc = desc;
    resolvedDesc.setResourceUses(resourceUses);
    return appendBuiltinTaskWithinMutation<PassTask>(payload, resolvedDesc, mutation, GpuTaskCommandRequirements{ .requiredCapabilities = GpuQueueCapability::Compute });
}

b8 GpuTaskGraph::bindBuiltinIndirectBuffer(
    const GpuGraphResourceId indirectParams,
    const u64 indirectOffsetBytes,
    const usize strideBytes,
    const u32 drawCount,
    BufferHandle& outIndirectBuffer,
    u32& outIndirectOffsetBytes,
    GraphicsVector<GpuTaskResourceUse>& resourceUses
){
    if(!validResource(indirectParams))
        return false;
    const GpuGraphResourceNode& indirectNode = m_resources[indirectParams.index];
    if(indirectNode.type != GpuGraphResourceType::Buffer || !indirectNode.buffer)
        return false;
    if(drawCount == 0u || (indirectOffsetBytes & 3u) != 0u || indirectOffsetBytes > Limit<u32>::s_Max)
        return false;
    if(static_cast<usize>(drawCount) > Limit<u64>::s_Max / strideBytes)
        return false;
    const u64 indirectBytes = static_cast<u64>(drawCount) * static_cast<u64>(strideBytes);
    if(!GpuTaskGraphBuiltinDetail::IsValidBufferSubrange(indirectNode.buffer->getCreationDescription(), indirectOffsetBytes, indirectBytes))
        return false;
    outIndirectBuffer = indirectNode.buffer;
    outIndirectOffsetBytes = static_cast<u32>(indirectOffsetBytes);
    return GpuTaskGraphBuiltinDetail::MergeBuiltinResourceUse(resourceUses, GpuTaskResourceUse{
        .resource = indirectParams,
        .range = GpuTaskResourceRange{ .bufferRange = BufferRange(indirectOffsetBytes, indirectBytes) },
        .requiredState = ResourceStates::IndirectArgument,
        .access = GpuTaskResourceAccess::Read,
    });
}

Expected<GpuTaskId> GpuTaskGraph::addGraphicsPassTask(const GpuTaskDesc& desc, const GpuGraphicsPassTaskDesc& passDesc){
    if(passDesc.acceptedToken)
        *passDesc.acceptedToken = {};

    DeclarationMutationScope mutation(*this);
    if(!mutation.valid())
        return MakeUnexpected(Failure{});

    GraphicsPipeline* const pipelinePtr = graphicsPipelineFor(passDesc.pipeline);
    if(!pipelinePtr || !passDesc.framebuffer || passDesc.drawMode >= GpuGraphicsDrawMode::kCount)
        return MakeUnexpected(Failure{});
    if(passDesc.vertexBufferCount != 0u && !passDesc.vertexBuffers)
        return MakeUnexpected(Failure{});

    using PassTask = __hidden_gpu_task_graph_builtin_passes::GraphicsPassTask;
    PassTask::Payload* const payloadObject = NewArenaObject<PassTask::Payload>(m_arena, m_arena);
    if(!payloadObject)
        return MakeUnexpected(Failure{});
    ProvisionalPayloadOwner<PassTask::Payload> payload(m_arena, payloadObject);
    payload->pipelineId = passDesc.pipeline;
    payload->pipeline = GraphicsPipelineHandle(pipelinePtr);
    const FramebufferDesc& fbDesc = passDesc.framebuffer->getDescription();
    if(fbDesc.colorAttachments.size() == 1u && !fbDesc.depthAttachment.valid() && fbDesc.colorAttachments[0u].texture)
        payload->colorAttachmentResource = findImportedTextureResource(fbDesc.colorAttachments[0u].texture);
    payload->drawMode = passDesc.drawMode;
    payload->drawArguments = passDesc.drawArguments;
    if(!__hidden_gpu_task_graph_builtin_passes::PopulateRasterPassPayloadCommon(*payload, passDesc))
        return rejectInvalidBuiltinPayload<PassTask>(payload);

    const b8 needsIndex = passDesc.drawMode == GpuGraphicsDrawMode::DrawIndexed || passDesc.drawMode == GpuGraphicsDrawMode::DrawIndexedIndirect;
    const b8 needsIndirect = passDesc.drawMode == GpuGraphicsDrawMode::DrawIndirect || passDesc.drawMode == GpuGraphicsDrawMode::DrawIndexedIndirect;
    const usize extraUses = passDesc.vertexBufferCount + (passDesc.indexBuffer.valid() ? 1u : 0u) + (needsIndirect ? 1u : 0u);
    GraphicsVector<GpuTaskResourceUse> resourceUses(m_arena);
    if(!GpuTaskGraphBuiltinDetail::MergeCallerTaskResourceUses(resourceUses, desc, extraUses))
        return rejectInvalidBuiltinPayload<PassTask>(payload);

    payload->vertexBuffers.reserve(passDesc.vertexBufferCount);
    for(usize vbIndex = 0u; vbIndex < passDesc.vertexBufferCount; ++vbIndex){
        const GpuGraphicsVertexBufferBinding& vb = passDesc.vertexBuffers[vbIndex];
        if(!validResource(vb.resource))
            return rejectInvalidBuiltinPayload<PassTask>(payload);
        const GpuGraphResourceNode& vbNode = m_resources[vb.resource.index];
        if(vbNode.type != GpuGraphResourceType::Buffer || !vbNode.buffer)
            return rejectInvalidBuiltinPayload<PassTask>(payload);
        const BufferDesc& vbDesc = vbNode.buffer->getCreationDescription();
        if(!vbDesc.isVertexBuffer || vb.offset >= vbDesc.byteSize)
            return rejectInvalidBuiltinPayload<PassTask>(payload);
        payload->vertexBuffers.push_back(__hidden_gpu_task_graph_builtin_passes::GraphicsVertexBufferEntry{
            .resource = vb.resource,
            .buffer = vbNode.buffer,
            .slot = vb.slot,
            .offset = vb.offset,
        });
        if(!GpuTaskGraphBuiltinDetail::MergeBuiltinResourceUse(resourceUses, GpuTaskResourceUse{
            .resource = vb.resource,
            .range = GpuTaskResourceRange{ .bufferRange = BufferRange(vb.offset, vbDesc.byteSize - vb.offset) },
            .requiredState = ResourceStates::VertexBuffer,
            .access = GpuTaskResourceAccess::Read,
        }))
            return rejectInvalidBuiltinPayload<PassTask>(payload);
    }

    if(passDesc.indexBuffer.valid()){
        if(!validResource(passDesc.indexBuffer))
            return rejectInvalidBuiltinPayload<PassTask>(payload);
        const GpuGraphResourceNode& ibNode = m_resources[passDesc.indexBuffer.index];
        if(ibNode.type != GpuGraphResourceType::Buffer || !ibNode.buffer)
            return rejectInvalidBuiltinPayload<PassTask>(payload);
        const BufferDesc& ibDesc = ibNode.buffer->getCreationDescription();
        if(!ibDesc.isIndexBuffer || (passDesc.indexFormat != Format::R16_UINT && passDesc.indexFormat != Format::R32_UINT) || passDesc.indexOffset >= ibDesc.byteSize)
            return rejectInvalidBuiltinPayload<PassTask>(payload);
        payload->indexResource = passDesc.indexBuffer;
        payload->indexBuffer = ibNode.buffer;
        payload->indexFormat = passDesc.indexFormat;
        payload->indexOffset = passDesc.indexOffset;
        if(!GpuTaskGraphBuiltinDetail::MergeBuiltinResourceUse(resourceUses, GpuTaskResourceUse{
            .resource = passDesc.indexBuffer,
            .range = GpuTaskResourceRange{ .bufferRange = BufferRange(passDesc.indexOffset, ibDesc.byteSize - passDesc.indexOffset) },
            .requiredState = ResourceStates::IndexBuffer,
            .access = GpuTaskResourceAccess::Read,
        }))
            return rejectInvalidBuiltinPayload<PassTask>(payload);
    }
    else if(needsIndex)
        return rejectInvalidBuiltinPayload<PassTask>(payload);

    if(needsIndirect){
        const usize strideBytes = passDesc.drawMode == GpuGraphicsDrawMode::DrawIndexedIndirect ? sizeof(DrawIndexedIndirectArguments) : sizeof(DrawIndirectArguments);
        payload->indirectDrawCount = passDesc.indirectDrawCount;
        if(!bindBuiltinIndirectBuffer(passDesc.indirectParams, passDesc.indirectOffsetBytes, strideBytes, passDesc.indirectDrawCount, payload->indirectBuffer, payload->indirectOffsetBytes, resourceUses))
            return rejectInvalidBuiltinPayload<PassTask>(payload);
    }

    GpuTaskDesc resolvedDesc = desc;
    resolvedDesc.setResourceUses(resourceUses);
    return appendBuiltinTaskWithinMutation<PassTask>(payload, resolvedDesc, mutation, GpuTaskCommandRequirements{ .requiredCapabilities = GpuQueueCapability::Graphics });
}

Expected<GpuTaskId> GpuTaskGraph::addMeshletPassTask(const GpuTaskDesc& desc, const GpuMeshletPassTaskDesc& passDesc){
    if(passDesc.acceptedToken)
        *passDesc.acceptedToken = {};

    DeclarationMutationScope mutation(*this);
    if(!mutation.valid())
        return MakeUnexpected(Failure{});

    MeshletPipeline* const pipelinePtr = meshletPipelineFor(passDesc.pipeline);
    if(!pipelinePtr || !passDesc.framebuffer)
        return MakeUnexpected(Failure{});

    const b8 useIndirect = passDesc.indirectParams.valid();
    if(!useIndirect && (passDesc.groupsX == 0u || passDesc.groupsY == 0u || passDesc.groupsZ == 0u))
        return MakeUnexpected(Failure{});

    using PassTask = __hidden_gpu_task_graph_builtin_passes::MeshletPassTask;
    PassTask::Payload* const payloadObject = NewArenaObject<PassTask::Payload>(m_arena);
    if(!payloadObject)
        return MakeUnexpected(Failure{});
    ProvisionalPayloadOwner<PassTask::Payload> payload(m_arena, payloadObject);
    payload->pipeline = MeshletPipelineHandle(pipelinePtr);
    payload->groupsX = passDesc.groupsX;
    payload->groupsY = passDesc.groupsY;
    payload->groupsZ = passDesc.groupsZ;
    if(!__hidden_gpu_task_graph_builtin_passes::PopulateRasterPassPayloadCommon(*payload, passDesc))
        return rejectInvalidBuiltinPayload<PassTask>(payload);

    GraphicsVector<GpuTaskResourceUse> resourceUses(m_arena);
    if(!GpuTaskGraphBuiltinDetail::MergeCallerTaskResourceUses(resourceUses, desc, useIndirect ? 1u : 0u))
        return rejectInvalidBuiltinPayload<PassTask>(payload);

    if(useIndirect){
        payload->indirectDrawCount = passDesc.indirectDrawCount;
        if(!bindBuiltinIndirectBuffer(passDesc.indirectParams, passDesc.indirectOffsetBytes, sizeof(DispatchMeshIndirectArguments), passDesc.indirectDrawCount, payload->indirectBuffer, payload->indirectOffsetBytes, resourceUses))
            return rejectInvalidBuiltinPayload<PassTask>(payload);
    }

    GpuTaskDesc resolvedDesc = desc;
    resolvedDesc.setResourceUses(resourceUses);
    return appendBuiltinTaskWithinMutation<PassTask>(payload, resolvedDesc, mutation, GpuTaskCommandRequirements{ .requiredCapabilities = GpuQueueCapability::Graphics });
}

Expected<GpuTaskId> GpuTaskGraph::addRayTracingPassTask(const GpuTaskDesc& desc, const GpuRayTracingPassTaskDesc& passDesc){
    if(passDesc.acceptedToken)
        *passDesc.acceptedToken = {};

    DeclarationMutationScope mutation(*this);
    if(!mutation.valid())
        return MakeUnexpected(Failure{});

    if(!passDesc.shaderTable || passDesc.dispatchArguments.width == 0u || passDesc.dispatchArguments.height == 0u || passDesc.dispatchArguments.depth == 0u)
        return MakeUnexpected(Failure{});
    if(passDesc.pipeline.valid()){
        RayTracingPipeline* const pipelinePtr = rayTracingPipelineFor(passDesc.pipeline);
        if(!pipelinePtr || pipelinePtr != &passDesc.shaderTable->getPipeline())
            return MakeUnexpected(Failure{});
    }

    using PassTask = __hidden_gpu_task_graph_builtin_passes::RayTracingPassTask;
    PassTask::Payload* const payloadObject = NewArenaObject<PassTask::Payload>(m_arena);
    if(!payloadObject)
        return MakeUnexpected(Failure{});
    ProvisionalPayloadOwner<PassTask::Payload> payload(m_arena, payloadObject);
    payload->shaderTable = passDesc.shaderTable;
    payload->descriptorHeap = passDesc.descriptorHeap;
    if(!__hidden_gpu_task_graph_builtin_passes::ValidateAndPopulatePassAccelStructHandles(passDesc.descriptorHeap, passDesc.accelStructHandles, payload->accelStructHandles, payload->accelStructCount))
        return rejectInvalidBuiltinPayload<PassTask>(payload);
    payload->dispatchArguments = passDesc.dispatchArguments;
    payload->acceptedToken = passDesc.acceptedToken;

    if(!GpuTaskGraphBuiltinDetail::ValidateAndCopyPushConstants(passDesc.pushConstantsData, passDesc.pushConstantsSizeBytes, payload->pushConstants, payload->pushConstantsSizeBytes))
        return rejectInvalidBuiltinPayload<PassTask>(payload);

    GpuTaskDesc resolvedDesc = desc;
    return appendBuiltinTaskWithinMutation<PassTask>(payload, resolvedDesc, mutation, GpuTaskCommandRequirements{ .requiredCapabilities = GpuQueueCapability::Compute });
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

