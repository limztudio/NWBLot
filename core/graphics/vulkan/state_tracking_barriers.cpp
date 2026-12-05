// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "backend.h"
#include "arena_names.h"
#include "state_tracking_detail.h"
#include "queue_barrier_scope_policy.h"

#include <core/common/log.h>

#include <global/containers.h>
#include <global/overflow.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace VulkanStateTrackingDetail{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


VkImageMemoryBarrier2 BuildTextureStateBarrier(
    const VkImage image,
    const VkImageAspectFlags aspectMask,
    const TextureSubresourceSet& subresources,
    const ResourceStates::Mask oldState,
    const ResourceStates::Mask stateBits,
    const b8 rayTracingStageAvailable
)noexcept{
    auto barrier = VulkanDetail::MakeVkStruct<VkImageMemoryBarrier2>(VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2);
    barrier.srcStageMask = VulkanDetail::GetVkPipelineStageFlags(oldState != ResourceStates::Unknown ? oldState : ResourceStates::Common, rayTracingStageAvailable);
    barrier.srcAccessMask = VulkanDetail::GetVkAccessFlags(oldState != ResourceStates::Unknown ? oldState : ResourceStates::Common);
    barrier.dstStageMask = VulkanDetail::GetVkPipelineStageFlags(stateBits, rayTracingStageAvailable);
    barrier.dstAccessMask = VulkanDetail::GetVkAccessFlags(stateBits);
    barrier.oldLayout = oldState != ResourceStates::Unknown ? VulkanDetail::GetVkImageLayout(oldState) : VK_IMAGE_LAYOUT_UNDEFINED;
    barrier.newLayout = VulkanDetail::GetVkImageLayout(stateBits);
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = image;

    barrier.subresourceRange = VulkanDetail::BuildImageSubresourceRange(subresources, aspectMask);

    return barrier;
}


b8 NeedsResourceStateBarrier(const ResourceStates::Mask oldState, const ResourceStates::Mask stateBits, const b8 uavBarrierEnabled, const b8 forceMemoryDependency)noexcept{
    return oldState != stateBits || forceMemoryDependency || (oldState == stateBits && uavBarrierEnabled);
}

b8 ImageBarrierOverlapsTextureSubresources(const VkImageMemoryBarrier2& barrier, const VkImage image, const VkImageAspectFlags aspectMask, const TextureSubresourceSet& subresources)noexcept{
    if(barrier.image != image || (barrier.subresourceRange.aspectMask & aspectMask) == 0u)
        return false;
    if(barrier.subresourceRange.levelCount == 0u || barrier.subresourceRange.layerCount == 0u || subresources.numMipLevels == 0u || subresources.numArraySlices == 0u)
        return false;

    return UnsignedRangesOverlap(barrier.subresourceRange.baseMipLevel, barrier.subresourceRange.levelCount, subresources.baseMipLevel, subresources.numMipLevels)
        && UnsignedRangesOverlap(barrier.subresourceRange.baseArrayLayer, barrier.subresourceRange.layerCount, subresources.baseArraySlice, subresources.numArraySlices);
}

void AppendTextureStateBarrier(
    Vector<VkImageMemoryBarrier2, Alloc::GlobalArena>& barriers,
    const VkImage image,
    const VkImageAspectFlags aspectMask,
    const ArraySlice arraySlice,
    const MipLevel mipLevel,
    const ResourceStates::Mask oldState,
    const ResourceStates::Mask stateBits,
    const b8 rayTracingStageAvailable
){
    barriers.push_back(BuildTextureStateBarrier(image, aspectMask, TextureSubresourceSet(mipLevel, 1u, arraySlice, 1u), oldState, stateBits, rayTracingStageAvailable));
}

void AppendTextureStateBarriersBefore(
    Vector<VkImageMemoryBarrier2, Alloc::GlobalArena>& barriers,
    const VkImage image,
    const VkImageAspectFlags aspectMask,
    const TextureSubresourceSet& subresources,
    const MipLevel mipEnd,
    const ArraySlice currentArraySlice,
    const MipLevel currentMipLevel,
    const ResourceStates::Mask oldState,
    const ResourceStates::Mask stateBits,
    const b8 rayTracingStageAvailable
){
    for(ArraySlice arraySlice = subresources.baseArraySlice; arraySlice <= currentArraySlice; ++arraySlice){
        const MipLevel previousMipEnd = arraySlice == currentArraySlice ? currentMipLevel : mipEnd;
        for(MipLevel mipLevel = subresources.baseMipLevel; mipLevel < previousMipEnd; ++mipLevel)
            AppendTextureStateBarrier(barriers, image, aspectMask, arraySlice, mipLevel, oldState, stateBits, rayTracingStageAvailable);
    }
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_state_tracking_barriers{

[[nodiscard]] constexpr b8 HasTextureWriteState(const ResourceStates::Mask states)noexcept{
    constexpr ResourceStates::Mask s_TextureWriteStates = ResourceStates::RenderTarget
        | ResourceStates::DepthWrite
        | ResourceStates::UnorderedAccess
        | ResourceStates::CopyDest
        | ResourceStates::ResolveDest
        | ResourceStates::ShadingRateSurface
    ;
    return (states & s_TextureWriteStates) != ResourceStates::Unknown;
}

[[nodiscard]] b8 SubresourcesEqual(const TextureSubresourceSet& lhs, const TextureSubresourceSet& rhs)noexcept{
    return lhs.baseMipLevel == rhs.baseMipLevel
        && lhs.numMipLevels == rhs.numMipLevels
        && lhs.baseArraySlice == rhs.baseArraySlice
        && lhs.numArraySlices == rhs.numArraySlices
    ;
}

};


void CommandList::beginBarrierBatch()noexcept{
    ++m_barrierBatchDepth;
}

void CommandList::endBarrierBatch()noexcept{
    FOUNDATION_ASSERT(m_barrierBatchDepth > 0u);
    if(m_barrierBatchDepth == 0u)
        return;
    --m_barrierBatchDepth;
    if(m_barrierBatchDepth == 0u && m_enableAutomaticBarriers && !m_renderPassActive && (!m_pendingImageBarriers.empty() || !m_pendingBufferBarriers.empty()) && publicCommandStateAccessible())
        commitBarriers();
}

void CommandList::setCopyDestBufferState(Buffer& buffer, const BufferRange& resolvedRange, const ResourceStates::Mask stateBits){
    const ResourceStates::Mask permanentState = m_stateTracker.getPermanentBufferState(&buffer);
    b8 forceWaw = false;
    if(permanentState == ResourceStates::Unknown && (stateBits & ResourceStates::CopyDest) != ResourceStates::Unknown){
        if(const StateTracker::BufferRangeStates* const existingRanges = m_stateTracker.findBufferRangesCached(buffer)){
            for(const StateTracker::BufferRangeState* it = StateTracker::FindFirstPotentiallyOverlappingRange(*existingRanges, resolvedRange.byteOffset); it != existingRanges->end(); ++it){
                if(it->range.byteOffset >= resolvedRange.end())
                    break;
                if(it->dirtyWrite && (it->state & ResourceStates::CopyDest) != ResourceStates::Unknown && it->range.intersect(resolvedRange).hasExtent()){
                    forceWaw = true;
                    break;
                }
            }
        }
    }
    setBufferStateValidated(buffer, stateBits, forceWaw, resolvedRange);
    if(!m_commandRecordingFailed && (stateBits & ResourceStates::CopyDest) != ResourceStates::Unknown)
        m_stateTracker.markBufferRangeDirtyWrite(buffer, resolvedRange, true);
}

void CommandList::setCopyDestTextureState(Texture& texture, const TextureSubresourceSet& resolvedSubresources){
    const ResourceStates::Mask permanentState = m_stateTracker.getPermanentTextureState(&texture);
    b8 forceWaw = false;
    if(permanentState == ResourceStates::Unknown){
        const MipLevel mipEnd = resolvedSubresources.baseMipLevel + resolvedSubresources.numMipLevels;
        const ArraySlice arrayEnd = resolvedSubresources.baseArraySlice + resolvedSubresources.numArraySlices;
        for(ArraySlice arraySlice = resolvedSubresources.baseArraySlice; arraySlice < arrayEnd && !forceWaw; ++arraySlice){
            for(MipLevel mipLevel = resolvedSubresources.baseMipLevel; mipLevel < mipEnd; ++mipLevel){
                const StateTracker::TextureSubresourceState current = m_stateTracker.getResolvedTransientTextureSubresourceState(texture, arraySlice, mipLevel);
                if(current.dirtyWrite && (current.state & ResourceStates::CopyDest) != ResourceStates::Unknown){
                    forceWaw = true;
                    break;
                }
            }
        }
    }
    setTextureState(&texture, resolvedSubresources, ResourceStates::CopyDest, forceWaw);
    if(!m_commandRecordingFailed && permanentState == ResourceStates::Unknown)
        m_stateTracker.markTextureSubresourcesDirtyWrite(texture, resolvedSubresources, true);
}

void CommandList::commitBarriers(){
    if(!validateCommandRecordingScope(FOUNDATION_TEXT("commit barriers")))
        return;

    if(m_pendingImageBarriers.empty() && m_pendingBufferBarriers.empty())
        return;

    executePipelineBarrier({}, { m_pendingImageBarriers.data(), m_pendingImageBarriers.size() }, { m_pendingBufferBarriers.data(), m_pendingBufferBarriers.size() });

    m_pendingImageBarriers.clear();
    m_pendingBufferBarriers.clear();
}

void CommandList::setTextureState(Texture* textureResource, TextureSubresourceSet subresources, ResourceStates::Mask stateBits, const b8 forceMemoryDependency){
    if(!textureResource)
        return;
    constexpr TStringView s_OperationName = FOUNDATION_TEXT("set texture state");
    if(!validateCommandRecordingScope(s_OperationName))
        return;
    if(!validateTextureForGpuState(textureResource, stateBits, s_OperationName))
        return;

    Texture& texture = *textureResource;
    const TextureSubresourceSet resolvedSubresources = subresources.resolve(texture.m_creationDesc, TextureSubresourceMipResolve::Range);
    if(!VulkanDetail::IsTextureSubresourceRangeValid(resolvedSubresources)){
        rejectCommandRecording(s_OperationName, VulkanStateTrackingDetail::s_SubresourceRangeOutsideTextureReason);
        return;
    }

    const ResourceStates::Mask permanentState = m_stateTracker.getPermanentTextureState(&texture);
    const b8 uavBarrierEnabled = ResourceStates::HasUnorderedAccess(stateBits) && m_stateTracker.isUavBarrierEnabledForTexture(texture);
    if(permanentState == ResourceStates::Unknown && resolvedSubresources.numMipLevels == 1u && resolvedSubresources.numArraySlices == 1u){
        const MipLevel mipLevel = resolvedSubresources.baseMipLevel;
        const ArraySlice arraySlice = resolvedSubresources.baseArraySlice;
        const TextureSubresourceStateKey key{ &texture, mipLevel, arraySlice };
        auto existing = !m_stateTracker.m_textureStates.empty() ? m_stateTracker.m_textureStates.find(key) : m_stateTracker.m_textureStates.end();
        const ResourceStates::Mask subresourceOldState = existing != m_stateTracker.m_textureStates.end()
            ? existing.value().state
            : ((texture.m_creationDesc.keepInitialState && texture.isRetainedSubresourceStateKnown(arraySlice, mipLevel)) ? texture.m_creationDesc.initialState : ResourceStates::Unknown);

        retainResource(&texture);
        if(!VulkanStateTrackingDetail::NeedsResourceStateBarrier(subresourceOldState, stateBits, uavBarrierEnabled, forceMemoryDependency))
            return;

        if(existing != m_stateTracker.m_textureStates.end()){
            existing.value().state = stateBits;
            existing.value().dirtyWrite = false;
        }
        else{
            m_stateTracker.m_textureStates.emplace(key, StateTracker::TextureSubresourceState{ stateBits, false });
            if(texture.m_creationDesc.keepInitialState)
                m_stateTracker.m_hasKeepInitialStateTextures = true;
        }
        m_stateTracker.updateRecentTextureCache(key, stateBits);

        VkImageMemoryBarrier2 barrier = VulkanStateTrackingDetail::BuildTextureStateBarrier(texture.m_image, texture.m_aspectMask, resolvedSubresources, subresourceOldState, stateBits, m_context.extensions.khrRayTracingPipeline);
        if(!m_enableAutomaticBarriers || m_barrierBatchDepth > 0u){
            m_pendingImageBarriers.push_back(barrier);
            return;
        }

        executePipelineBarrier({}, { &barrier, 1u }, {});
        return;
    }

    ResourceStates::Mask oldState = ResourceStates::Unknown;
    b8 firstSubresource = true;
    b8 needsBarrier = false;
    b8 usePerSubresourceBarriers = false;
    const MipLevel mipEnd = resolvedSubresources.baseMipLevel + resolvedSubresources.numMipLevels;
    const ArraySlice arrayEnd = resolvedSubresources.baseArraySlice + resolvedSubresources.numArraySlices;
    const usize subresourceCount = static_cast<usize>(resolvedSubresources.numMipLevels) * static_cast<usize>(resolvedSubresources.numArraySlices);
    usize firstBarrierIndex = m_pendingImageBarriers.size();

    for(ArraySlice arraySlice = resolvedSubresources.baseArraySlice; arraySlice < arrayEnd; ++arraySlice){
        for(MipLevel mipLevel = resolvedSubresources.baseMipLevel; mipLevel < mipEnd; ++mipLevel){
            const ResourceStates::Mask subresourceOldState = permanentState == ResourceStates::Unknown ? m_stateTracker.getResolvedTransientTextureState(texture, arraySlice, mipLevel) : permanentState;

            if(firstSubresource){
                oldState = subresourceOldState;
                firstSubresource = false;
            }
            else if(subresourceOldState != oldState && !usePerSubresourceBarriers){
                usePerSubresourceBarriers = true;
                firstBarrierIndex = m_pendingImageBarriers.size();
                ::ContainerDetail::ReserveAdditionalCapacity(m_pendingImageBarriers, subresourceCount);
                if(VulkanStateTrackingDetail::NeedsResourceStateBarrier(oldState, stateBits, uavBarrierEnabled, forceMemoryDependency)){
                    VulkanStateTrackingDetail::AppendTextureStateBarriersBefore(m_pendingImageBarriers, texture.m_image, texture.m_aspectMask, resolvedSubresources, mipEnd, arraySlice, mipLevel, oldState, stateBits, m_context.extensions.khrRayTracingPipeline);
                }
            }

            const b8 subresourceNeedsBarrier = VulkanStateTrackingDetail::NeedsResourceStateBarrier(subresourceOldState, stateBits, uavBarrierEnabled, forceMemoryDependency);
            if(subresourceNeedsBarrier){
                needsBarrier = true;
                if(usePerSubresourceBarriers){
                    VulkanStateTrackingDetail::AppendTextureStateBarrier(m_pendingImageBarriers, texture.m_image, texture.m_aspectMask, arraySlice, mipLevel, subresourceOldState, stateBits, m_context.extensions.khrRayTracingPipeline);
                }
            }
        }
    }

    retainResource(&texture);
    if(!needsBarrier)
        return;

    if(!usePerSubresourceBarriers){
        VkImageMemoryBarrier2 barrier = VulkanStateTrackingDetail::BuildTextureStateBarrier(texture.m_image, texture.m_aspectMask, resolvedSubresources, oldState, stateBits, m_context.extensions.khrRayTracingPipeline);

        if(permanentState == ResourceStates::Unknown)
            m_stateTracker.beginTrackingResolvedTransientTexture(texture, resolvedSubresources, stateBits);

        if(!m_enableAutomaticBarriers || m_barrierBatchDepth > 0u){
            m_pendingImageBarriers.push_back(barrier);
            return;
        }

        executePipelineBarrier({}, { &barrier, 1u }, {});
        return;
    }

    if(permanentState == ResourceStates::Unknown)
        m_stateTracker.beginTrackingResolvedTransientTexture(texture, resolvedSubresources, stateBits);

    if(!m_enableAutomaticBarriers || m_barrierBatchDepth > 0u)
        return;

    const usize newBarrierCount = m_pendingImageBarriers.size() - firstBarrierIndex;
    if(newBarrierCount == 0)
        return;

    executePipelineBarrier({}, { m_pendingImageBarriers.data() + firstBarrierIndex, newBarrierCount }, {});
    m_pendingImageBarriers.resize(firstBarrierIndex);
}

void CommandList::setAccelStructState(RayTracingAccelStruct* accelStructResource, ResourceStates::Mask stateBits, const b8 forceMemoryDependency){
    if(!accelStructResource)
        return;

    auto& as = *MakeNotNull(accelStructResource);
    if(as.m_buffer)
        setBufferState(as.m_buffer.get(), stateBits, forceMemoryDependency);
}

void CommandList::transitionBindlessResources(const GpuDescriptorHeap& heap, const Span<const GpuResourceBinding> bindings){
    if(bindings.empty() || !m_enableAutomaticBarriers)
        return;

    constexpr TStringView s_OperationName = FOUNDATION_TEXT("transition bindless resources");
    if(!validateCommandRecordingScope(s_OperationName))
        return;
    if(&heap.m_context != &m_context){
        rejectCommandRecording(s_OperationName, FOUNDATION_TEXT("descriptor heap belongs to another device"));
        return;
    }

    if(m_hasPendingBufferCopies)
        flushPendingBufferCopies();

    Alloc::ScratchArena scratchArena(VulkanArenaScope::s_DescriptorBindingArena);
    Vector<GpuDescriptorHeap::ResolvedBindlessResource, Alloc::ScratchArena> resolved(scratchArena);
    if(!heap.resolveBindlessResources(bindings, resolved)){
        rejectCommandRecording(s_OperationName, FOUNDATION_TEXT("failed to resolve bindless descriptor resources"));
        return;
    }
    if(resolved.empty())
        return;

    struct MergedBufferUse{
        Buffer* buffer = nullptr;
        BufferRange range{};
        ResourceStates::Mask readStates = ResourceStates::Unknown;
        b8 isWrite = false;
        b8 updateState = false;
    };
    struct MergedTextureUse{
        Texture* texture = nullptr;
        TextureSubresourceSet subresources{};
        ResourceStates::Mask readStates = ResourceStates::Unknown;
        b8 isWrite = false;
        b8 updateState = false;
    };

    Vector<MergedBufferUse, Alloc::ScratchArena> bufferUses(scratchArena);
    Vector<MergedTextureUse, Alloc::ScratchArena> textureUses(scratchArena);
    bufferUses.reserve(resolved.size());
    textureUses.reserve(resolved.size());

    for(const GpuDescriptorHeap::ResolvedBindlessResource& entry : resolved){
        if(entry.kind == GpuDescriptorHeap::ResolvedBindlessResource::Kind::Buffer || entry.kind == GpuDescriptorHeap::ResolvedBindlessResource::Kind::AccelStruct){
            Buffer* const targetBuffer = entry.kind == GpuDescriptorHeap::ResolvedBindlessResource::Kind::AccelStruct
                ? (entry.accelStruct ? entry.accelStruct->getBackingBuffer() : nullptr)
                : entry.buffer;
            if(!targetBuffer)
                continue;
            const BufferRange targetRange = entry.kind == GpuDescriptorHeap::ResolvedBindlessResource::Kind::AccelStruct
                ? BufferRange(0u, targetBuffer->m_creationDesc.byteSize)
                : entry.bufferRange.resolve(targetBuffer->m_creationDesc);
            if(!targetRange.hasExtent())
                continue;

            b8 merged = false;
            for(MergedBufferUse& existing : bufferUses){
                if(existing.buffer == targetBuffer && existing.range == targetRange){
                    existing.isWrite = existing.isWrite || entry.isWrite;
                    if(!entry.isWrite)
                        existing.readStates |= entry.targetState;
                    merged = true;
                    break;
                }
            }
            if(!merged){
                bufferUses.push_back(MergedBufferUse{
                    targetBuffer,
                    targetRange,
                    entry.isWrite ? ResourceStates::Unknown : entry.targetState,
                    entry.isWrite,
                    false
                });
            }
            if(entry.kind == GpuDescriptorHeap::ResolvedBindlessResource::Kind::AccelStruct && entry.accelStruct)
                retainResource(entry.accelStruct);
            continue;
        }

        if(entry.kind == GpuDescriptorHeap::ResolvedBindlessResource::Kind::Texture && entry.texture){
            const TextureSubresourceSet resolvedSubresources = entry.textureSubresources.resolve(entry.texture->m_creationDesc, TextureSubresourceMipResolve::Range);
            if(!VulkanDetail::IsTextureSubresourceRangeValid(resolvedSubresources))
                continue;

            b8 merged = false;
            for(MergedTextureUse& existing : textureUses){
                if(existing.texture == entry.texture && __hidden_state_tracking_barriers::SubresourcesEqual(existing.subresources, resolvedSubresources)){
                    existing.isWrite = existing.isWrite || entry.isWrite;
                    if(!entry.isWrite)
                        existing.readStates |= entry.targetState;
                    merged = true;
                    break;
                }
            }
            if(!merged){
                textureUses.push_back(MergedTextureUse{
                    entry.texture,
                    resolvedSubresources,
                    entry.isWrite ? ResourceStates::Unknown : entry.targetState,
                    entry.isWrite,
                    false
                });
            }
        }
    }

    const b8 computeOnlyQueue = m_creationDesc.queueType == CommandQueue::Compute;
    const b8 rayTracingStageAvailable = m_context.extensions.khrRayTracingPipeline;

    // Pass 1: inspect pre-dispatch states and enqueue all required barriers before mutating dirtyWrite.
    for(MergedBufferUse& use : bufferUses){
        Buffer& buffer = *use.buffer;
        const ResourceStates::Mask targetState = use.isWrite ? ResourceStates::UnorderedAccess : use.readStates;
        const ResourceStates::Mask permanentState = m_stateTracker.getPermanentBufferState(&buffer);
        if(permanentState != ResourceStates::Unknown){
            if(!use.isWrite && !VulkanDetail::HasBufferDeviceWriteState(permanentState) && (permanentState & targetState) == targetState){
                retainResource(&buffer);
                continue;
            }
            if(!validateBufferForGpuStateValidated(&buffer, targetState, s_OperationName))
                return;
            if(VulkanDetail::HasBufferDeviceWriteState(permanentState) || VulkanDetail::HasBufferDeviceWriteState(targetState))
                registerHostReadbackBuffer(buffer);
            const b8 uavBarrierEnabled = use.isWrite && m_stateTracker.isUavBarrierEnabledForBuffer(buffer);
            if(VulkanStateTrackingDetail::NeedsResourceStateBarrier(permanentState, targetState, uavBarrierEnabled, false))
                m_pendingBufferBarriers.push_back(VulkanStateTrackingDetail::BuildBufferStateBarrier(buffer.m_buffer, use.range, permanentState, targetState, rayTracingStageAvailable, computeOnlyQueue));
            retainResource(&buffer);
            continue;
        }

        if(!validateBufferForGpuStateValidated(&buffer, targetState, s_OperationName))
            return;

        const ResourceStates::Mask fallbackState = buffer.isRetainedStateKnown() ? buffer.m_creationDesc.initialState : ResourceStates::Unknown;
        const b8 uavBarrierEnabled = use.isWrite && m_stateTracker.isUavBarrierEnabledForBuffer(buffer);
        const StateTracker::BufferRangeStates* const existingRanges = m_stateTracker.findBufferRangesCached(buffer);

        b8 allSatisfied = true;
        b8 needDirtyUpdate = use.isWrite;
        const auto inspectPiece = [&](const BufferRange piece, const ResourceStates::Mask oldState, const b8 oldDirtyWrite){
            if(!piece.hasExtent())
                return;
            const b8 piecePreserved = !use.isWrite
                && oldState != ResourceStates::Unknown
                && !VulkanDetail::HasBufferDeviceWriteState(oldState)
                && (oldState & targetState) == targetState;
            if(piecePreserved)
                return;

            allSatisfied = false;
            if(VulkanDetail::HasBufferDeviceWriteState(oldState) || VulkanDetail::HasBufferDeviceWriteState(targetState))
                registerHostReadbackBuffer(buffer);

            const b8 needsBarrier = (oldState != targetState) || (use.isWrite && oldDirtyWrite && uavBarrierEnabled);
            if(needsBarrier){
                m_pendingBufferBarriers.push_back(VulkanStateTrackingDetail::BuildBufferStateBarrier(buffer.m_buffer, piece, oldState, targetState, rayTracingStageAvailable, computeOnlyQueue));
                needDirtyUpdate = true;
            }
            else if(oldState != targetState || oldDirtyWrite != use.isWrite){
                needDirtyUpdate = true;
            }
        };

        u64 cursor = use.range.byteOffset;
        if(existingRanges && !existingRanges->empty() && use.range.byteOffset < existingRanges->back().range.end()){
            for(const StateTracker::BufferRangeState* it = StateTracker::FindFirstPotentiallyOverlappingRange(*existingRanges, use.range.byteOffset); it != existingRanges->end(); ++it){
                if(it->range.byteOffset >= use.range.end())
                    break;
                const BufferRange overlap = it->range.intersect(use.range);
                if(!overlap.hasExtent())
                    continue;
                if(cursor < overlap.byteOffset)
                    inspectPiece(BufferRange(cursor, overlap.byteOffset - cursor), fallbackState, false);
                inspectPiece(overlap, it->state, it->dirtyWrite);
                cursor = overlap.end();
            }
        }
        if(cursor < use.range.end())
            inspectPiece(BufferRange(cursor, use.range.end() - cursor), fallbackState, false);

        if(use.isWrite)
            registerHostReadbackBuffer(buffer);
        use.updateState = !allSatisfied || needDirtyUpdate;
        retainResource(&buffer);
    }

    for(MergedTextureUse& use : textureUses){
        Texture& texture = *use.texture;
        const ResourceStates::Mask targetState = use.isWrite ? ResourceStates::UnorderedAccess : use.readStates;
        const ResourceStates::Mask permanentState = m_stateTracker.getPermanentTextureState(&texture);
        if(permanentState != ResourceStates::Unknown){
            if(!use.isWrite && !__hidden_state_tracking_barriers::HasTextureWriteState(permanentState) && (permanentState & targetState) == targetState){
                retainResource(&texture);
                continue;
            }
            if(!validateTextureForGpuState(&texture, targetState, s_OperationName))
                return;
            const b8 uavBarrierEnabled = use.isWrite && m_stateTracker.isUavBarrierEnabledForTexture(texture);
            if(VulkanStateTrackingDetail::NeedsResourceStateBarrier(permanentState, targetState, uavBarrierEnabled, false))
                m_pendingImageBarriers.push_back(VulkanStateTrackingDetail::BuildTextureStateBarrier(texture.m_image, texture.m_aspectMask, use.subresources, permanentState, targetState, rayTracingStageAvailable));
            retainResource(&texture);
            continue;
        }

        if(!validateTextureForGpuState(&texture, targetState, s_OperationName))
            return;

        const b8 uavBarrierEnabled = use.isWrite && m_stateTracker.isUavBarrierEnabledForTexture(texture);
        const MipLevel mipEnd = use.subresources.baseMipLevel + use.subresources.numMipLevels;
        const ArraySlice arrayEnd = use.subresources.baseArraySlice + use.subresources.numArraySlices;
        const usize subresourceCount = static_cast<usize>(use.subresources.numMipLevels) * static_cast<usize>(use.subresources.numArraySlices);

        ResourceStates::Mask firstOldState = ResourceStates::Unknown;
        b8 firstSubresource = true;
        b8 uniformOldState = true;
        b8 anyBarrierNeeded = false;
        b8 anyStateChangeNeeded = false;

        for(ArraySlice arraySlice = use.subresources.baseArraySlice; arraySlice < arrayEnd; ++arraySlice){
            for(MipLevel mipLevel = use.subresources.baseMipLevel; mipLevel < mipEnd; ++mipLevel){
                const StateTracker::TextureSubresourceState sub = m_stateTracker.getResolvedTransientTextureSubresourceState(texture, arraySlice, mipLevel);
                if(firstSubresource){
                    firstOldState = sub.state;
                    firstSubresource = false;
                }
                else if(sub.state != firstOldState){
                    uniformOldState = false;
                }

                const b8 preserved = !use.isWrite
                    && sub.state != ResourceStates::Unknown
                    && !__hidden_state_tracking_barriers::HasTextureWriteState(sub.state)
                    && (sub.state & targetState) == targetState;
                if(preserved)
                    continue;

                anyStateChangeNeeded = true;
                if((sub.state != targetState) || (use.isWrite && sub.dirtyWrite && uavBarrierEnabled))
                    anyBarrierNeeded = true;
            }
        }

        if(anyBarrierNeeded){
            if(uniformOldState){
                m_pendingImageBarriers.push_back(VulkanStateTrackingDetail::BuildTextureStateBarrier(texture.m_image, texture.m_aspectMask, use.subresources, firstOldState, targetState, rayTracingStageAvailable));
            }
            else{
                ::ContainerDetail::ReserveAdditionalCapacity(m_pendingImageBarriers, subresourceCount);
                for(ArraySlice arraySlice = use.subresources.baseArraySlice; arraySlice < arrayEnd; ++arraySlice){
                    for(MipLevel mipLevel = use.subresources.baseMipLevel; mipLevel < mipEnd; ++mipLevel){
                        const StateTracker::TextureSubresourceState sub = m_stateTracker.getResolvedTransientTextureSubresourceState(texture, arraySlice, mipLevel);
                        const b8 preserved = !use.isWrite
                            && sub.state != ResourceStates::Unknown
                            && !__hidden_state_tracking_barriers::HasTextureWriteState(sub.state)
                            && (sub.state & targetState) == targetState;
                        if(preserved)
                            continue;
                        if((sub.state != targetState) || (use.isWrite && sub.dirtyWrite && uavBarrierEnabled))
                            VulkanStateTrackingDetail::AppendTextureStateBarrier(m_pendingImageBarriers, texture.m_image, texture.m_aspectMask, arraySlice, mipLevel, sub.state, targetState, rayTracingStageAvailable);
                    }
                }
            }
        }

        use.updateState = anyStateChangeNeeded || use.isWrite;
        retainResource(&texture);
    }

    // Pass 2: update tracked states (read-only first, then writes so overlapping writes dominate).
    for(const b8 passWrite : { false, true }){
        for(const MergedBufferUse& use : bufferUses){
            if(use.isWrite != passWrite || !use.updateState)
                continue;
            const ResourceStates::Mask targetState = use.isWrite ? ResourceStates::UnorderedAccess : use.readStates;
            m_stateTracker.beginTrackingTransientBuffer(*use.buffer, targetState, use.range, false, use.isWrite);
        }
        for(const MergedTextureUse& use : textureUses){
            if(use.isWrite != passWrite || !use.updateState)
                continue;
            const ResourceStates::Mask targetState = use.isWrite ? ResourceStates::UnorderedAccess : use.readStates;
            m_stateTracker.beginTrackingResolvedTransientTexture(*use.texture, use.subresources, targetState, use.isWrite);
        }
    }

    if(m_barrierBatchDepth == 0u && !m_renderPassActive && (!m_pendingImageBarriers.empty() || !m_pendingBufferBarriers.empty()))
        commitBarriers();
}

void CommandList::executePipelineBarrier(const Span<VkMemoryBarrier2> memoryBarriers, const Span<VkImageMemoryBarrier2> imageBarriers, const Span<VkBufferMemoryBarrier2> bufferBarriers){
    constexpr TStringView s_OperationName = FOUNDATION_TEXT("pipeline barrier");
    if(!validateCommandRecordingScope(s_OperationName))
        return;
    executePipelineBarrierValidated(memoryBarriers, imageBarriers, bufferBarriers, s_OperationName);
}

void CommandList::executePipelineBarrierValidated(const Span<VkMemoryBarrier2> memoryBarriers, const Span<VkImageMemoryBarrier2> imageBarriers, const Span<VkBufferMemoryBarrier2> bufferBarriers, const TStringView operationName){
    if(m_hasPendingBufferCopies)
        flushPendingBufferCopies();

    m_graphicsBuffersValidatedInPass = false;

    auto depInfo = VulkanDetail::MakeVkStruct<VkDependencyInfo>(VK_STRUCTURE_TYPE_DEPENDENCY_INFO);
    depInfo.memoryBarrierCount = static_cast<u32>(memoryBarriers.size());
    depInfo.pMemoryBarriers = memoryBarriers.data();
    depInfo.imageMemoryBarrierCount = static_cast<u32>(imageBarriers.size());
    depInfo.pImageMemoryBarriers = imageBarriers.data();
    depInfo.bufferMemoryBarrierCount = static_cast<u32>(bufferBarriers.size());
    depInfo.pBufferMemoryBarriers = bufferBarriers.data();

    Framebuffer* resumeFramebuffer = nullptr;
    if(m_renderPassActive){
        resumeFramebuffer = m_renderPassFramebuffer;

        const auto attachmentOverlapsBarrier = [&](const FramebufferAttachment& attachment)noexcept{
            if(!attachment.texture)
                return false;

            const TextureSubresourceSet resolvedSubresources = attachment.subresources.resolve(attachment.texture->m_creationDesc, TextureSubresourceMipResolve::Single);
            for(u32 index = 0u; index < depInfo.imageMemoryBarrierCount; ++index){
                if(VulkanStateTrackingDetail::ImageBarrierOverlapsTextureSubresources(depInfo.pImageMemoryBarriers[index], attachment.texture->m_image, attachment.texture->m_aspectMask, resolvedSubresources))
                    return true;
            }
            return false;
        };

        const FramebufferDesc& framebufferDesc = resumeFramebuffer->m_desc;
        b8 attachmentTransitioned = attachmentOverlapsBarrier(framebufferDesc.depthAttachment) || attachmentOverlapsBarrier(framebufferDesc.shadingRateAttachment);
        for(const FramebufferAttachment& attachment : framebufferDesc.colorAttachments)
            attachmentTransitioned = attachmentTransitioned || attachmentOverlapsBarrier(attachment);
        if(attachmentTransitioned)
            resumeFramebuffer = nullptr;

        endDynamicRendering();
        m_renderPassActive = false;
        m_renderPassFramebuffer = nullptr;
        if(!resumeFramebuffer)
            invalidateGraphicsDrawValidationCache();
    }

    const GpuQueueCapability::Mask exactQueueCapabilities = m_hasCachedPhysicalQueueInfo ? m_cachedPhysicalQueueInfo.capabilities : GpuQueueCapability::None;
    if(!m_universalGraphicsCompute){
        const auto normalizeBarrierScopes = [&](const auto barriers)noexcept{
            for(auto& barrier : barriers){
                QueueBarrierScopePolicy::Normalize(exactQueueCapabilities, barrier.srcStageMask, barrier.srcAccessMask);
                QueueBarrierScopePolicy::Normalize(exactQueueCapabilities, barrier.dstStageMask, barrier.dstAccessMask);
            }
        };
        normalizeBarrierScopes(memoryBarriers);
        normalizeBarrierScopes(imageBarriers);
        normalizeBarrierScopes(bufferBarriers);
    }

    m_context.deviceDispatch.vkCmdPipelineBarrier2(m_currentCmdBuf->m_cmdBuf, &depInfo);

    if(resumeFramebuffer){
        RenderPassParameters params = {};
        if(beginDynamicRendering(*resumeFramebuffer, params)){
            m_renderPassActive = true;
            m_renderPassFramebuffer = resumeFramebuffer;
        }
        else
            rejectCommandRecording(operationName, FOUNDATION_TEXT("dynamic rendering could not resume after the barrier"));
    }
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

