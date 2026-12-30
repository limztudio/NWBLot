// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "command_ir_internal.h"

#include <core/graphics/backend_selection/backend.h>
#include <core/graphics/backend_selection/resource_validation.h>
#include <core/graphics/rhi/queue_sharing.h>
#include <core/task/gpu/graph/task_graph.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_gpu_command_ir_compute{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] static GpuCommandIrReplayError::Enum ValidateIndirectBuffer(const GpuPhysicalQueueInfo& queue, Buffer& buffer, CommandList& commandList)noexcept{
    if(!GraphicsBackend::IsBufferReadyForState(commandList.getDevice(), ResourceStates::IndirectArgument, &buffer))
        return GpuCommandIrReplayError::BackendResourceNotReady;
    if(!ResourceQueueAdmissionAdmitsQueue(buffer.getQueueAdmissionSnapshot(), queue))
        return GpuCommandIrReplayError::BackendResourceNotReady;
    const ResourceStates::Mask permanentState = commandList.getPermanentBufferState(&buffer);
    if(permanentState != ResourceStates::Unknown && permanentState != ResourceStates::IndirectArgument)
        return GpuCommandIrReplayError::PermanentResourceStateMismatch;
    return GpuCommandIrReplayError::None;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 GpuCommandIrCapture::captureSetComputeState(const GpuTaskId task, const GpuSubmissionPacketId packet, const GpuPhysicalQueueId queue, const GpuCommandIrComputeStateDesc& state){
    if(
        !state.pipeline.valid()
        || state.pipeline.generation != task.generation
        || !state.pipelineOwner
        || (state.indirectResource.valid() && (state.indirectResource.generation != task.generation || !state.indirectBuffer))
        || (!state.indirectResource.valid() && state.indirectBuffer)
    )
        return false;

    GpuCommandIrComputeStateOwner owner;
    owner.pipeline = state.pipelineOwner;
    owner.indirectBuffer = state.indirectBuffer;
    owner.indirectResource = state.indirectResource;

    GpuCommandIrSetComputeStateRecord record;
    GpuCommandIrDetail::InitializeRecord(record, GpuCommandIrWireOpcode::SetComputeState, task, packet, queue);
    record.pipelineIndex = state.pipeline.index;
    record.indirectResourceIndex = state.indirectResource.valid() ? state.indirectResource.index : Limit<u32>::s_Max;
    record.stateOwnerIndex = m_owners ? static_cast<u32>(m_owners->computeStateOwners.size()) : 0u;
    return appendRasterBytes(task, packet, queue, BinaryByteView{ reinterpret_cast<const u8*>(&record), sizeof(record) }, {}, nullptr, nullptr, &owner, nullptr);
}

b8 GpuCommandIrCapture::captureBindComputeHeap(
    GpuDescriptorHeap& heap,
    GraphicsArena& ownerArena,
    const GpuTaskId task,
    const GpuSubmissionPacketId packet,
    const GpuPhysicalQueueId queue,
    const GpuGraphPipelineId pipeline,
    const ComputePipelineHandle& pipelineOwner,
    const Span<const GpuDescriptorHandle> accelStructHandles,
    const GpuCommandIrOwnerAnchor& descriptorOwner
){
    if(!pipeline.valid() || pipeline.generation != task.generation || !pipelineOwner || !heap.isInitialized())
        return false;

    GpuCommandIrComputeHeapOwner owner;
    if(!CopyUniqueAccelStructHandles(accelStructHandles, owner.accelStructHandles, owner.accelStructCount))
        return false;
    if(owner.accelStructCount != 0u && !heap.hasAccelStructLayout())
        return false;

    GpuCommandIrOwnerAnchor leaseAnchor = retainDescriptorHeapLease(heap, ownerArena);
    if(!leaseAnchor.valid())
        return false;

    owner.pipeline = pipelineOwner;
    owner.heap = &heap;
    owner.lease = Move(leaseAnchor);
    owner.descriptors = descriptorOwner;

    GpuCommandIrBindComputeHeapRecord record;
    GpuCommandIrDetail::InitializeRecord(record, GpuCommandIrWireOpcode::BindComputeHeap, task, packet, queue);
    record.pipelineIndex = pipeline.index;
    record.heapOwnerIndex = m_owners ? static_cast<u32>(m_owners->computeHeapOwners.size()) : 0u;
    record.accelStructCount = owner.accelStructCount;
    record.accelStructHash = HashAccelStructHandleList(Span<const GpuDescriptorHandle>{ owner.accelStructHandles.data(), owner.accelStructCount });
    if(!appendRasterBytes(task, packet, queue, BinaryByteView{ reinterpret_cast<const u8*>(&record), sizeof(record) }, {}, nullptr, nullptr, nullptr, &owner))
        return false;

    if(m_owners && !m_owners->computeHeapOwners.empty() && (m_owners->cachedLeaseHeap != &heap || m_owners->cachedLeaseArena != &ownerArena)){
        m_owners->cachedLeaseHeap = &heap;
        m_owners->cachedLeaseArena = &ownerArena;
        m_owners->cachedLease = m_owners->computeHeapOwners.back().lease;
    }
    return true;
}

b8 GpuCommandIrCapture::captureBindComputeHeap(
    GpuDescriptorHeap& heap,
    GraphicsArena& ownerArena,
    const GpuTaskId task,
    const GpuSubmissionPacketId packet,
    const GpuPhysicalQueueId queue,
    const GpuGraphPipelineId pipeline,
    const ComputePipelineHandle& pipelineOwner,
    const Span<const GpuDescriptorHandle> accelStructHandles
){
    return captureBindComputeHeap(heap, ownerArena, task, packet, queue, pipeline, pipelineOwner, accelStructHandles, GpuCommandIrOwnerAnchor{});
}

b8 GpuCommandIrCapture::captureDispatch(const GpuTaskId task, const GpuSubmissionPacketId packet, const GpuPhysicalQueueId queue, const u32 groupsX, const u32 groupsY, const u32 groupsZ){
    if(groupsX == 0u || groupsY == 0u || groupsZ == 0u)
        return false;

    GpuCommandIrDispatchRecord record;
    GpuCommandIrDetail::InitializeRecord(record, GpuCommandIrWireOpcode::Dispatch, task, packet, queue);
    record.groupsX = groupsX;
    record.groupsY = groupsY;
    record.groupsZ = groupsZ;
    return appendRasterBytes(task, packet, queue, BinaryByteView{ reinterpret_cast<const u8*>(&record), sizeof(record) }, {}, nullptr, nullptr);
}

b8 GpuCommandIrCapture::captureDispatchIndirect(const GpuTaskId task, const GpuSubmissionPacketId packet, const GpuPhysicalQueueId queue, const u32 offsetBytes){
    if((offsetBytes & 3u) != 0u)
        return false;

    GpuCommandIrDispatchIndirectRecord record;
    GpuCommandIrDetail::InitializeRecord(record, GpuCommandIrWireOpcode::DispatchIndirect, task, packet, queue);
    record.offsetBytes = offsetBytes;
    return appendRasterBytes(task, packet, queue, BinaryByteView{ reinterpret_cast<const u8*>(&record), sizeof(record) }, {}, nullptr, nullptr);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace GpuCommandIrDetail{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


GpuCommandIrReplayError::Enum ValidateComputeWireGraphOperation(
    const GpuCommandIrWireOpcode::Enum opcode,
    const u8* const recordPtr,
    const GpuTaskId taskId,
    const GpuTaskGraphDeclarationReadView& graph,
    const GpuTaskGraphTaskView& task,
    ComputeReplayState& state
)noexcept{
    const u64 generation = taskId.generation;
    switch(opcode){
    case GpuCommandIrWireOpcode::SetComputeState:{
        const auto wire = ReadWirePod<GpuCommandIrSetComputeStateRecord>(recordPtr);
        const GpuGraphPipelineId pipeline{ .generation = generation, .index = wire.pipelineIndex };
        if(!graph.validPipeline(pipeline) || graph.pipelineTypeAt(pipeline.index) != GpuGraphPipelineType::Compute)
            return GpuCommandIrReplayError::InvalidComputeState;

        GpuGraphResourceId indirectResource;
        if(wire.indirectResourceIndex != Limit<u32>::s_Max){
            indirectResource = GpuGraphResourceId{ .generation = generation, .index = wire.indirectResourceIndex };
            if(!graph.validResource(indirectResource) || graph.resourceTypeAt(indirectResource.index) != GpuGraphResourceType::Buffer)
                return GpuCommandIrReplayError::InvalidResource;
            if(!FindTaskResourceUse(task, indirectResource, ResourceStates::IndirectArgument, GpuTaskResourceAccess::Read))
                return GpuCommandIrReplayError::ResourceUseMismatch;
        }

        state.active = true;
        state.task = taskId;
        state.pipeline = pipeline;
        state.indirectResource = indirectResource;
        state.stateOwnerIndex = wire.stateOwnerIndex;
        state.heapBound = false;
        return GpuCommandIrReplayError::None;
    }
    case GpuCommandIrWireOpcode::BindComputeHeap:{
        const auto wire = ReadWirePod<GpuCommandIrBindComputeHeapRecord>(recordPtr);
        const GpuGraphPipelineId pipeline{ .generation = generation, .index = wire.pipelineIndex };
        if(!state.active || state.task != taskId || pipeline != state.pipeline || wire.heapOwnerIndex == Limit<u32>::s_Max)
            return GpuCommandIrReplayError::InvalidComputeState;
        state.heapBound = true;
        return GpuCommandIrReplayError::None;
    }
    case GpuCommandIrWireOpcode::Dispatch:{
        const auto wire = ReadWirePod<GpuCommandIrDispatchRecord>(recordPtr);
        if(!state.active || state.task != taskId)
            return GpuCommandIrReplayError::InvalidComputeState;
        if(wire.groupsX == 0u || wire.groupsY == 0u || wire.groupsZ == 0u)
            return GpuCommandIrReplayError::InvalidComputeDispatch;
        return GpuCommandIrReplayError::None;
    }
    case GpuCommandIrWireOpcode::DispatchIndirect:{
        const auto wire = ReadWirePod<GpuCommandIrDispatchIndirectRecord>(recordPtr);
        if(!state.active || state.task != taskId || !state.indirectResource.valid())
            return GpuCommandIrReplayError::InvalidComputeState;
        if((wire.offsetBytes & 3u) != 0u)
            return GpuCommandIrReplayError::InvalidComputeDispatch;
        return GpuCommandIrReplayError::None;
    }
    default:
        return GpuCommandIrReplayError::InvalidComputeState;
    }
}

GpuCommandIrReplayError::Enum ValidateComputeWireBackendOperand(
    const GpuCommandIrWireOpcode::Enum opcode,
    const u8* const recordPtr,
    const GpuTaskId taskId,
    const OwnerTableView& owners,
    const GpuTaskGraphDeclarationReadView& graph,
    const GpuPhysicalQueueInfo& queue,
    const u64 recordIndex,
    CommandList& commandList,
    BackendComputeReplayState& state
)noexcept{
    const u64 generation = taskId.generation;
    Device& device = commandList.getDevice();
    switch(opcode){
    case GpuCommandIrWireOpcode::SetComputeState:{
        const auto wire = ReadWirePod<GpuCommandIrSetComputeStateRecord>(recordPtr);
        const GpuCommandIrComputeStateOwner* const owner = owners.computeStateOwner(wire.stateOwnerIndex);
        const GpuGraphPipelineId pipeline{ .generation = generation, .index = wire.pipelineIndex };
        if(!owner || owner->recordIndex != recordIndex || !owner->pipeline || owner->pipeline.get() != graph.computePipelineFor(pipeline))
            return GpuCommandIrReplayError::InvalidComputeOwner;
        if(owner->pipeline->getDeviceGeneration() != device.getDeviceGeneration())
            return GpuCommandIrReplayError::BackendResourceNotReady;

        Buffer* indirectPtr = nullptr;
        GpuGraphResourceId indirectResource;
        if(wire.indirectResourceIndex != Limit<u32>::s_Max){
            indirectResource = GpuGraphResourceId{ .generation = generation, .index = wire.indirectResourceIndex };
            if(owner->indirectResource != indirectResource || !owner->indirectBuffer || owner->indirectBuffer.get() != graph.bufferForResource(indirectResource))
                return GpuCommandIrReplayError::InvalidComputeOwner;
            const GpuCommandIrReplayError::Enum bufferErr = __hidden_gpu_command_ir_compute::ValidateIndirectBuffer(queue, *owner->indirectBuffer, commandList);
            if(bufferErr != GpuCommandIrReplayError::None)
                return bufferErr;
            indirectPtr = owner->indirectBuffer.get();
        }
        else if(owner->indirectResource.valid() || owner->indirectBuffer)
            return GpuCommandIrReplayError::InvalidComputeOwner;

        state.active = true;
        state.task = taskId;
        state.pipeline = pipeline;
        state.indirectResource = indirectResource;
        state.pipelinePtr = owner->pipeline.get();
        state.indirectBufferPtr = indirectPtr;
        state.heapBound = false;
        return GpuCommandIrReplayError::None;
    }
    case GpuCommandIrWireOpcode::BindComputeHeap:{
        const auto wire = ReadWirePod<GpuCommandIrBindComputeHeapRecord>(recordPtr);
        const GpuCommandIrComputeHeapOwner* const owner = owners.computeHeapOwner(wire.heapOwnerIndex);
        if(!state.active || !owner || owner->recordIndex != recordIndex || owner->heap != &device.getDescriptorHeap() || !owner->pipeline || owner->pipeline.get() != state.pipelinePtr || !owner->lease.valid())
            return GpuCommandIrReplayError::InvalidComputeOwner;
        if(!owner->heap->isInitialized())
            return GpuCommandIrReplayError::BackendResourceNotReady;
        if(
            owner->accelStructCount > s_MaxBoundAccelStructHandles
            || owner->accelStructCount != wire.accelStructCount
            || HashAccelStructHandleList(Span<const GpuDescriptorHandle>{ owner->accelStructHandles.data(), owner->accelStructCount }) != wire.accelStructHash
            || (owner->accelStructCount != 0u && !owner->heap->hasAccelStructLayout())
        )
            return GpuCommandIrReplayError::InvalidComputeOwner;
        state.heapBound = true;
        return GpuCommandIrReplayError::None;
    }
    case GpuCommandIrWireOpcode::Dispatch:
        return state.active && state.pipelinePtr ? GpuCommandIrReplayError::None : GpuCommandIrReplayError::InvalidComputeState;
    case GpuCommandIrWireOpcode::DispatchIndirect:{
        const auto wire = ReadWirePod<GpuCommandIrDispatchIndirectRecord>(recordPtr);
        if(!state.active || !state.pipelinePtr || !state.indirectBufferPtr)
            return GpuCommandIrReplayError::InvalidComputeState;
        const BufferDesc& desc = state.indirectBufferPtr->getCreationDescription();
        if(wire.offsetBytes > desc.byteSize || sizeof(DispatchIndirectArguments) > desc.byteSize - wire.offsetBytes)
            return GpuCommandIrReplayError::InvalidComputeDispatch;
        return GpuCommandIrReplayError::None;
    }
    default:
        return GpuCommandIrReplayError::InvalidComputeState;
    }
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

