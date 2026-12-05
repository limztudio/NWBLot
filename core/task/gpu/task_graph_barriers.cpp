// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "task_graph.h"
#include "compiler.h"
#include "compiler_internal.h"

#include <core/graphics/backend_selection/backend.h>
#include <core/graphics/rhi/command.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 GpuTaskGraph::applyCompiledBarrier(
    const GpuCompiledGraph& compiledGraph,
    const GpuCompiledGraph::ReadView& planAccess,
    const GpuPacketRecordingAccess& recordingAccess,
    const GpuTaskId& task,
    const GpuCompiledBarrier& barrier,
    CommandList& commandList
)const{
    return applyCompiledBarriers(compiledGraph, planAccess, recordingAccess, task, Span<const GpuCompiledBarrier>(&barrier, 1u), commandList);
}

b8 GpuTaskGraph::applyCompiledBarriers(
    const GpuCompiledGraph& compiledGraph,
    const GpuCompiledGraph::ReadView& planAccess,
    const GpuPacketRecordingAccess& recordingAccess,
    const GpuTaskId& task,
    const Span<const GpuCompiledBarrier> barriers,
    CommandList& commandList
)const{
    if(!recordingAccess.validForTask(*this, compiledGraph, planAccess, task))
        return false;
    for(const GpuCompiledBarrier& barrier : barriers){
        if(!applyCompiledBarrierValidated(planAccess, barrier, commandList))
            return false;
    }
    return true;
}

b8 GpuTaskGraph::applyCompiledBarrierValidated(
    const GpuCompiledGraph::ReadView& planAccess,
    const GpuCompiledBarrier& barrier,
    CommandList& commandList
)const{
    if(!validResource(barrier.resource) || barrier.type >= GpuCompiledBarrierType::kCount)
        return false;

    const GpuGraphResourceNode& resource = m_resources[barrier.resource.index];
    const auto resolveOwnershipQueues = [&]()noexcept{
        const GpuPhysicalQueueInfo* const sourceQueue = planAccess.queueInfo(barrier.sourceQueue);
        const GpuPhysicalQueueInfo* const destinationQueue = planAccess.queueInfo(barrier.destinationQueue);
        return sourceQueue && destinationQueue && sourceQueue->queueClass < CommandQueue::kCount && destinationQueue->queueClass < CommandQueue::kCount;
    };
    switch(barrier.type){
    case GpuCompiledBarrierType::TextureTransition:
    case GpuCompiledBarrierType::TextureUav:{
        if(resource.type != GpuGraphResourceType::Texture || !resource.texture)
            return false;
        const ResourceStates::Mask permanentState = commandList.getPermanentTextureState(resource.texture.get());
        if(permanentState != ResourceStates::Unknown && permanentState != barrier.after)
            return false;
        if(barrier.isGraphInitialState){
            if(barrier.before == ResourceStates::Unknown)
                return false;
            commandList.seedTextureState(resource.texture.get(), barrier.range.textureSubresources, barrier.before);
        }
        commandList.setTextureState(resource.texture.get(), barrier.range.textureSubresources, barrier.after, barrier.forceMemoryDependency);
        return true;
    }
    case GpuCompiledBarrierType::BufferTransition:
    case GpuCompiledBarrierType::BufferUav:{
        if(resource.type != GpuGraphResourceType::Buffer || !resource.buffer)
            return false;
        const ResourceStates::Mask permanentState = commandList.getPermanentBufferState(resource.buffer.get());
        if(permanentState != ResourceStates::Unknown && permanentState != barrier.after)
            return false;
        if(barrier.isGraphInitialState){
            if(barrier.before == ResourceStates::Unknown)
                return false;
            commandList.seedBufferState(resource.buffer.get(), barrier.before, barrier.range.bufferRange);
        }
        commandList.setBufferState(resource.buffer.get(), barrier.after, barrier.forceMemoryDependency, barrier.range.bufferRange);
        return true;
    }
    case GpuCompiledBarrierType::TextureStateExport:{
        if(resource.type != GpuGraphResourceType::Texture || !resource.texture)
            return false;
        const ResourceStates::Mask permanentState = commandList.getPermanentTextureState(resource.texture.get());
        if(permanentState != ResourceStates::Unknown && permanentState != barrier.after)
            return false;
        commandList.setTextureState(resource.texture.get(), barrier.range.textureSubresources, barrier.after);
        commandList.beginTrackingTextureState(resource.texture.get(), barrier.range.textureSubresources, barrier.after);
        return true;
    }
    case GpuCompiledBarrierType::BufferStateExport:{
        if(resource.type != GpuGraphResourceType::Buffer || !resource.buffer)
            return false;
        const ResourceStates::Mask permanentState = commandList.getPermanentBufferState(resource.buffer.get());
        if(permanentState != ResourceStates::Unknown && permanentState != barrier.after)
            return false;
        commandList.setBufferState(resource.buffer.get(), barrier.after, false, barrier.range.bufferRange);
        commandList.beginTrackingBufferState(resource.buffer.get(), barrier.after, barrier.range.bufferRange);
        return true;
    }
    case GpuCompiledBarrierType::AccelStructStateExport:{
        if(resource.type != GpuGraphResourceType::AccelStruct || !resource.accelStruct)
            return false;
        Buffer* const backingBuffer = resource.accelStruct->getBackingBuffer();
        if(!backingBuffer)
            return false;
        const ResourceStates::Mask permanentState = commandList.getPermanentBufferState(backingBuffer);
        if(permanentState != ResourceStates::Unknown && permanentState != barrier.after)
            return false;
        commandList.setAccelStructState(resource.accelStruct.get(), barrier.after);
        commandList.beginTrackingBufferState(backingBuffer, barrier.after);
        return true;
    }
    case GpuCompiledBarrierType::AccelStructTransition:
    case GpuCompiledBarrierType::AccelStructUav:{
        if(resource.type != GpuGraphResourceType::AccelStruct || !resource.accelStruct)
            return false;
        Buffer* const backingBuffer = resource.accelStruct->getBackingBuffer();
        if(!backingBuffer)
            return false;
        const ResourceStates::Mask permanentState = commandList.getPermanentBufferState(backingBuffer);
        if(permanentState != ResourceStates::Unknown && permanentState != barrier.after)
            return false;
        if(barrier.isGraphInitialState){
            if(barrier.before == ResourceStates::Unknown)
                return false;
            if(!commandList.hasExplicitBufferState(backingBuffer))
                commandList.beginTrackingBufferState(backingBuffer, barrier.before);
        }
        commandList.setAccelStructState(resource.accelStruct.get(), barrier.after, barrier.forceMemoryDependency);
        return true;
    }
    case GpuCompiledBarrierType::TextureOwnershipRelease:{
        const GpuPhysicalQueueInfo* const sourceQueue = planAccess.queueInfo(barrier.sourceQueue);
        const GpuPhysicalQueueInfo* const destinationQueue = planAccess.queueInfo(barrier.destinationQueue);
        if(resource.type != GpuGraphResourceType::Texture || !resource.texture || !resolveOwnershipQueues() || commandList.getResolvedDescription().physicalQueue != sourceQueue->id)
            return false;
        if(commandList.getPermanentTextureState(resource.texture.get()) != ResourceStates::Unknown)
            return false;
        commandList.releaseTextureOwnership(resource.texture.get(), barrier.range.textureSubresources, destinationQueue->id);
        return true;
    }
    case GpuCompiledBarrierType::BufferOwnershipRelease:{
        const GpuPhysicalQueueInfo* const sourceQueue = planAccess.queueInfo(barrier.sourceQueue);
        const GpuPhysicalQueueInfo* const destinationQueue = planAccess.queueInfo(barrier.destinationQueue);
        if(resource.type != GpuGraphResourceType::Buffer || !resource.buffer || !resolveOwnershipQueues() || commandList.getResolvedDescription().physicalQueue != sourceQueue->id)
            return false;
        if(commandList.getPermanentBufferState(resource.buffer.get()) != ResourceStates::Unknown)
            return false;
        commandList.releaseBufferOwnership(resource.buffer.get(), destinationQueue->id, barrier.range.bufferRange);
        return true;
    }
    case GpuCompiledBarrierType::AccelStructOwnershipRelease:{
        const GpuPhysicalQueueInfo* const sourceQueue = planAccess.queueInfo(barrier.sourceQueue);
        const GpuPhysicalQueueInfo* const destinationQueue = planAccess.queueInfo(barrier.destinationQueue);
        if(resource.type != GpuGraphResourceType::AccelStruct || !resource.accelStruct || !resolveOwnershipQueues() || commandList.getResolvedDescription().physicalQueue != sourceQueue->id)
            return false;
        Buffer* const backingBuffer = resource.accelStruct->getBackingBuffer();
        if(!backingBuffer)
            return false;
        if(commandList.getPermanentBufferState(backingBuffer) != ResourceStates::Unknown)
            return false;
        commandList.releaseBufferOwnership(backingBuffer, destinationQueue->id);
        return true;
    }
    case GpuCompiledBarrierType::TextureOwnershipAcquire:
    case GpuCompiledBarrierType::BufferOwnershipAcquire:
    case GpuCompiledBarrierType::AccelStructOwnershipAcquire:{
        const GpuPhysicalQueueInfo* const destinationQueue = planAccess.queueInfo(barrier.destinationQueue);
        if(!resolveOwnershipQueues() || commandList.getResolvedDescription().physicalQueue != destinationQueue->id)
            return false;

        return true;
    }
    default:
        return false;
    }
}

b8 GpuTaskGraph::seedTaskRetainedResourceStates(const GpuCompiledGraph& compiledGraph, const GpuCompiledGraph::ReadView& planAccess, const GpuPacketRecordingAccess& recordingAccess, const GpuTaskId& taskID, CommandList& commandList)const{
    if(!recordingAccess.validForTask(*this, compiledGraph, planAccess, taskID) || !validTask(taskID))
        return false;

    const GpuTaskNode& task = m_tasks[taskID.index];
    FOUNDATION_ASSERT(task.resourceUseOffset <= m_resourceUses.size() && task.resourceUseCount <= m_resourceUses.size() - task.resourceUseOffset);
    const GpuTaskResourceUse* const resourceUses = task.resourceUseCount != 0u ? m_resourceUses.data() + task.resourceUseOffset : nullptr;
    for(usize useIndex = 0u; useIndex < task.resourceUseCount; ++useIndex){
        const GpuTaskResourceUse& use = resourceUses[useIndex];
        if(!validResource(use.resource))
            return false;

        const GpuGraphResourceNode& resource = m_resources[use.resource.index];
        if(resource.type == GpuGraphResourceType::HazardDomain)
            continue;
        if(use.requiredState == ResourceStates::Unknown)
            return false;
        switch(resource.type){
        case GpuGraphResourceType::Texture:{
            if(!resource.texture)
                return false;
            const TextureDesc& description = resource.texture->getCreationDescription();
            if(!description.keepInitialState || description.initialState != use.requiredState)
                continue;

            const TextureSubresourceSet subresources = use.range.textureSubresources.resolve(description, TextureSubresourceMipResolve::Range);
            if(subresources.numMipLevels == 0u || subresources.numArraySlices == 0u)
                return false;

            const MipLevel mipEnd = subresources.baseMipLevel + subresources.numMipLevels;
            const ArraySlice arrayEnd = subresources.baseArraySlice + subresources.numArraySlices;
            b8 stateMatches = true;
            for(ArraySlice arraySlice = subresources.baseArraySlice; arraySlice < arrayEnd; ++arraySlice){
                for(MipLevel mipLevel = subresources.baseMipLevel; mipLevel < mipEnd; ++mipLevel){
                    if(commandList.getTextureSubresourceState(resource.texture.get(), arraySlice, mipLevel) != use.requiredState){
                        stateMatches = false;
                        break;
                    }
                }
                if(!stateMatches)
                    break;
            }
            if(!stateMatches)
                continue;
            commandList.beginTrackingTextureState(resource.texture.get(), subresources, use.requiredState);
            break;
        }
        case GpuGraphResourceType::Buffer:{
            if(!resource.buffer)
                return false;
            const BufferDesc& description = resource.buffer->getCreationDescription();
            if(!description.keepInitialState || description.initialState != use.requiredState)
                continue;
            if(commandList.getBufferState(resource.buffer.get(), use.range.bufferRange) != use.requiredState)
                continue;
            commandList.beginTrackingBufferState(resource.buffer.get(), use.requiredState, use.range.bufferRange);
            break;
        }
        case GpuGraphResourceType::AccelStruct:{
            b8 alreadySeededByTask = false;
            for(usize previousUseIndex = 0u; previousUseIndex < useIndex; ++previousUseIndex){
                const GpuTaskResourceUse& previousUse = resourceUses[previousUseIndex];
                if(previousUse.resource == use.resource){
                    alreadySeededByTask = true;
                    break;
                }
            }
            if(alreadySeededByTask)
                continue;

            RayTracingAccelStruct* const accelStruct = resource.accelStruct.get();
            Buffer* const backingBuffer = accelStruct ? accelStruct->getBackingBuffer() : nullptr;
            if(!backingBuffer)
                return false;
            const BufferDesc& description = backingBuffer->getCreationDescription();
            if(!description.keepInitialState || description.initialState != use.requiredState)
                continue;
            if(commandList.getBufferState(backingBuffer) != use.requiredState)
                return false;
            commandList.beginTrackingBufferState(backingBuffer, use.requiredState);
            break;
        }
        default:
            break;
        }
    }
    return true;
}

b8 GpuTaskGraph::reconcileTaskExitResourceStates(
    const GpuCompiledGraph& compiledGraph,
    const GpuCompiledGraph::ReadView& planAccess,
    const GpuPacketRecordingAccess& recordingAccess,
    const GpuTaskId& taskID,
    const Span<const GpuCompiledBarrier> epilogueBarriers,
    CommandList& commandList
)const{
    if(!recordingAccess.validForTask(*this, compiledGraph, planAccess, taskID) || !validTask(taskID))
        return false;
    if(!commandList.hasCommandBuffer() || commandList.commandRecordingFailed())
        return false;

    const GpuTaskNode& task = m_tasks[taskID.index];
    FOUNDATION_ASSERT(task.resourceUseOffset <= m_resourceUses.size() && task.resourceUseCount <= m_resourceUses.size() - task.resourceUseOffset);
    const GpuTaskResourceUse* const resourceUses = task.resourceUseCount != 0u ? m_resourceUses.data() + task.resourceUseOffset : nullptr;

    for(usize useIndex = 0u; useIndex < task.resourceUseCount; ++useIndex){
        const GpuTaskResourceUse& use = resourceUses[useIndex];
        if(!validResource(use.resource))
            return false;
        if(use.requiredState == ResourceStates::Unknown)
            continue;

        const GpuGraphResourceNode& resource = m_resources[use.resource.index];
        if(resource.type == GpuGraphResourceType::HazardDomain)
            continue;

        b8 overriddenLater = false;
        for(usize nextIndex = useIndex + 1u; nextIndex < task.resourceUseCount; ++nextIndex){
            const GpuTaskResourceUse& nextUse = resourceUses[nextIndex];
            if(nextUse.resource == use.resource && GpuTaskGraphCompilerDetail::RangeContainsForType(resource.type, nextUse.range, use.range)){
                overriddenLater = true;
                break;
            }
        }
        if(overriddenLater)
            continue;

        b8 coveredByExportBarrier = false;
        for(const GpuCompiledBarrier& barrier : epilogueBarriers){
            if(barrier.resource != use.resource)
                continue;
            const b8 isExportType = barrier.type == GpuCompiledBarrierType::TextureStateExport
                || barrier.type == GpuCompiledBarrierType::BufferStateExport
                || barrier.type == GpuCompiledBarrierType::AccelStructStateExport;
            if(isExportType && GpuTaskGraphCompilerDetail::RangeContainsForType(resource.type, barrier.range, use.range)){
                coveredByExportBarrier = true;
                break;
            }
        }
        if(coveredByExportBarrier)
            continue;

        switch(resource.type){
        case GpuGraphResourceType::Buffer:{
            Buffer* const buffer = resource.buffer.get();
            if(!buffer || commandList.getPermanentBufferState(buffer) != ResourceStates::Unknown)
                continue;
            if(commandList.getBufferState(buffer, use.range.bufferRange) != use.requiredState)
                commandList.setBufferState(buffer, use.requiredState, false, use.range.bufferRange);
            break;
        }
        case GpuGraphResourceType::Texture:{
            Texture* const texture = resource.texture.get();
            if(!texture || commandList.getPermanentTextureState(texture) != ResourceStates::Unknown)
                continue;
            const TextureSubresourceSet resolved = use.range.textureSubresources.resolve(texture->getCreationDescription(), TextureSubresourceMipResolve::Range);
            if(resolved.numMipLevels == 0u || resolved.numArraySlices == 0u)
                continue;
            b8 anyDiverged = false;
            const ArraySlice arrayEnd = resolved.baseArraySlice + resolved.numArraySlices;
            const MipLevel mipEnd = resolved.baseMipLevel + resolved.numMipLevels;
            for(ArraySlice arraySlice = resolved.baseArraySlice; arraySlice < arrayEnd && !anyDiverged; ++arraySlice){
                for(MipLevel mipLevel = resolved.baseMipLevel; mipLevel < mipEnd; ++mipLevel){
                    if(commandList.getTextureSubresourceState(texture, arraySlice, mipLevel) != use.requiredState){
                        anyDiverged = true;
                        break;
                    }
                }
            }
            if(anyDiverged)
                commandList.setTextureState(texture, resolved, use.requiredState, false);
            break;
        }
        case GpuGraphResourceType::AccelStruct:{
            RayTracingAccelStruct* const accelStruct = resource.accelStruct.get();
            Buffer* const backingBuffer = accelStruct ? accelStruct->getBackingBuffer() : nullptr;
            if(!backingBuffer || commandList.getPermanentBufferState(backingBuffer) != ResourceStates::Unknown)
                continue;
            if(commandList.getBufferState(backingBuffer) != use.requiredState)
                commandList.setAccelStructState(accelStruct, use.requiredState, false);
            break;
        }
        default:
            break;
        }
    }
    return !commandList.commandRecordingFailed();
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

