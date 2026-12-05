// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "backend.h"
#include "arena_names.h"
#include "state_tracking_detail.h"

#include <core/common/log.h>

#include <global/containers.h>
#include <global/termination.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


void StateTracker::beginRecordingAttempt()noexcept{
    FOUNDATION_ASSERT(!m_recordingAttemptActive);
    m_attemptPermanentTextures.clear();
    m_attemptPermanentBuffers.clear();
    m_recordingAttemptActive = true;
}

void StateTracker::commitRecordingAttempt()noexcept{
    static_assert(noexcept(m_attemptPermanentTextures.clear()), "accepted texture journal release must be non-throwing");
    static_assert(noexcept(m_attemptPermanentBuffers.clear()), "accepted buffer journal release must be non-throwing");
    if(!m_recordingAttemptActive)
        TerminateInvariant();
    m_attemptPermanentTextures.clear();
    m_attemptPermanentBuffers.clear();
    m_recordingAttemptActive = false;
}

void StateTracker::rollbackRecordingAttempt()noexcept{
    if(!m_recordingAttemptActive)
        return;

    for(const auto texture : m_attemptPermanentTextures){
        const auto found = m_permanentTextureStates.find(texture);
        if(found != m_permanentTextureStates.end())
            m_permanentTextureStates.erase(found);
    }
    for(const auto buffer : m_attemptPermanentBuffers){
        const auto found = m_permanentBufferStates.find(buffer);
        if(found != m_permanentBufferStates.end())
            m_permanentBufferStates.erase(found);
    }

    m_attemptPermanentTextures.clear();
    m_attemptPermanentBuffers.clear();
    m_recordingAttemptActive = false;
}

void StateTracker::setPermanentTextureState(Texture& texture, ResourceStates::Mask state){
    if(state == ResourceStates::Unknown)
        return;

    invalidateTextureCache();
    const auto existing = m_permanentTextureStates.find(MakeNotNull(&texture));
    if(existing != m_permanentTextureStates.end())
        return;

    if(m_recordingAttemptActive)
        m_attemptPermanentTextures.push_back(MakeNotNull(&texture));

    if(!m_permanentTextureStates.emplace(MakeNotNull(&texture), PermanentTextureStateValue{ TextureHandle(&texture, TextureHandle::deleter_type(&texture.m_context.objectArena)), state }).second){
        if(m_recordingAttemptActive)
            m_attemptPermanentTextures.pop_back();
        FOUNDATION_ASSERT(false);
    }
}

void StateTracker::setPermanentBufferState(Buffer& buffer, ResourceStates::Mask state){
    if(state == ResourceStates::Unknown)
        return;

    const auto existing = m_permanentBufferStates.find(MakeNotNull(&buffer));
    if(existing != m_permanentBufferStates.end())
        return;

    if(m_recordingAttemptActive)
        m_attemptPermanentBuffers.push_back(MakeNotNull(&buffer));

    if(!m_permanentBufferStates.emplace(MakeNotNull(&buffer), PermanentBufferStateValue{ BufferHandle(&buffer, BufferHandle::deleter_type(&buffer.m_context.objectArena)), state }).second){
        if(m_recordingAttemptActive)
            m_attemptPermanentBuffers.pop_back();
        FOUNDATION_ASSERT(false);
    }
}

ResourceStates::Mask StateTracker::getPermanentTextureState(Texture* texture)const noexcept{
    if(!texture || m_permanentTextureStates.empty())
        return ResourceStates::Unknown;

    const auto existing = m_permanentTextureStates.find(MakeNotNull(texture));
    return existing != m_permanentTextureStates.end() ? existing.value().state : ResourceStates::Unknown;
}

ResourceStates::Mask StateTracker::getPermanentBufferState(Buffer* buffer)const noexcept{
    if(!buffer || m_permanentBufferStates.empty())
        return ResourceStates::Unknown;

    const auto existing = m_permanentBufferStates.find(MakeNotNull(buffer));
    return existing != m_permanentBufferStates.end() ? existing.value().state : ResourceStates::Unknown;
}

ResourceStates::Mask StateTracker::getTextureState(Texture* texture, ArraySlice arraySlice, MipLevel mipLevel)const noexcept{
    if(!texture)
        return ResourceStates::Unknown;

    if(!m_permanentTextureStates.empty()){
        auto permIt = m_permanentTextureStates.find(MakeNotNull(texture));
        if(permIt != m_permanentTextureStates.end())
            return permIt.value().state;
    }

    const auto state = getTransientTextureState(*texture, arraySlice, mipLevel);
    return state ? *state : ResourceStates::Unknown;
}

b8 StateTracker::hasExplicitTextureSubresourceState(Texture* const texture, const ArraySlice arraySlice, const MipLevel mipLevel)const noexcept{
    if(!texture)
        return false;
    if(!m_permanentTextureStates.empty() && m_permanentTextureStates.find(MakeNotNull(texture)) != m_permanentTextureStates.end())
        return true;
    return !m_textureStates.empty() && m_textureStates.find(TextureSubresourceStateKey{ texture, mipLevel, arraySlice }) != m_textureStates.end();
}

void StateTracker::beginTrackingTexture(Texture& texture, TextureSubresourceSet subresources, ResourceStates::Mask state){
    if(isPermanentTexture(texture))
        return;

    beginTrackingTransientTexture(texture, subresources, state);
}

void StateTracker::appendKeepInitialStateBarriers(TrackedCommandBuffer& commandBuffer, Vector<VkImageMemoryBarrier2, Alloc::GlobalArena>& imageBarriers, Vector<VkBufferMemoryBarrier2, Alloc::GlobalArena>& bufferBarriers){
    if(m_hasKeepInitialStateTextures){
        for(auto it = m_textureStates.begin(); it != m_textureStates.end(); ++it){
            const TextureSubresourceStateKey& key = it->first;
            FOUNDATION_ASSERT(key.texture);

            const TextureDesc& desc = key.texture->getCreationDescription();
            const ResourceStates::Mask currentState = it.value().state;
            if(!desc.keepInitialState)
                continue;

            auto& texture = *MakeNotNull(key.texture);
            if(currentState == desc.initialState){
                commandBuffer.appendRetainedTextureStateCommit(texture, key.mipLevel, key.arraySlice);
                continue;
            }

            imageBarriers.push_back(VulkanStateTrackingDetail::BuildTextureStateBarrier(
                texture.m_image,
                texture.m_aspectMask,
                TextureSubresourceSet(key.mipLevel, 1u, key.arraySlice, 1u),
                currentState,
                desc.initialState,
                m_context.extensions.khrRayTracingPipeline
            ));
            it.value().state = desc.initialState;
            it.value().dirtyWrite = false;
            commandBuffer.appendRetainedTextureStateCommit(texture, key.mipLevel, key.arraySlice);
        }
    }

    if(m_hasKeepInitialStateBuffers){
        for(auto it = m_bufferStates.begin(); it != m_bufferStates.end(); ++it){
            if(it.value().empty())
                continue;
            auto& buffer = *MakeNotNull(it->first.get());
            if(!buffer.m_creationDesc.keepInitialState)
                continue;

            const BufferDesc& desc = buffer.m_creationDesc;
            for(BufferRangeState& entry : it.value()){
                if(entry.state != desc.initialState){
                    bufferBarriers.push_back(VulkanStateTrackingDetail::BuildBufferStateBarrier(buffer.m_buffer, entry.range, entry.state, desc.initialState, m_context.extensions.khrRayTracingPipeline));
                    entry.state = desc.initialState;
                    entry.dirtyWrite = false;
                }
            }
            if(buffer.isRetainedStateKnown() || hasExplicitBufferStateFromRanges(&it.value(), BufferRange(0u, desc.byteSize))){
                commandBuffer.m_resourceReferences.appendBufferStateCommit(buffer);
                commandBuffer.m_pendingCommitFlags |= TrackedCommandBuffer::s_CommitBufferStates;
            }
        }
    }
}

b8 StateTracker::isUavBarrierEnabledForTexture(Texture& texture)const noexcept{
    if(m_textureUavBarriers.empty())
        return true;
    const auto found = m_textureUavBarriers.find(MakeNotNull(&texture));
    return found == m_textureUavBarriers.end() || found.value().enableBarriers;
}

b8 StateTracker::isUavBarrierEnabledForBuffer(Buffer& buffer)const noexcept{
    if(m_bufferUavBarriers.empty())
        return true;
    const auto found = m_bufferUavBarriers.find(MakeNotNull(&buffer));
    return found == m_bufferUavBarriers.end() || found.value().enableBarriers;
}

void StateTracker::setEnableUavBarriersForTexture(Texture& texture, b8 enableBarriers){
    auto found = m_textureUavBarriers.find(MakeNotNull(&texture));
    if(found != m_textureUavBarriers.end()){
        found.value().enableBarriers = enableBarriers;
        return;
    }

    if(!m_textureUavBarriers.emplace(MakeNotNull(&texture), TextureUavBarrierPolicyValue{ TextureHandle(&texture, TextureHandle::deleter_type(&m_context.objectArena)), enableBarriers }).second)
        FOUNDATION_ASSERT(false);
}

void StateTracker::setEnableUavBarriersForBuffer(Buffer& buffer, b8 enableBarriers){
    auto found = m_bufferUavBarriers.find(MakeNotNull(&buffer));
    if(found != m_bufferUavBarriers.end()){
        found.value().enableBarriers = enableBarriers;
        return;
    }

    if(!m_bufferUavBarriers.emplace(MakeNotNull(&buffer), BufferUavBarrierPolicyValue{ BufferHandle(&buffer, BufferHandle::deleter_type(&m_context.objectArena)), enableBarriers }).second)
        FOUNDATION_ASSERT(false);
}

Expected<ResourceStates::Mask> StateTracker::getTransientTextureState(Texture& texture, ArraySlice arraySlice, MipLevel mipLevel)const noexcept{
    const TextureDesc& desc = texture.getCreationDescription();
    if(mipLevel >= desc.mipLevels || arraySlice >= desc.arraySize)
        return MakeUnexpected(Failure{});

    return getResolvedTransientTextureState(texture, arraySlice, mipLevel);
}

StateTracker::TextureSubresourceState StateTracker::getResolvedTransientTextureSubresourceState(Texture& texture, ArraySlice arraySlice, MipLevel mipLevel)const noexcept{
    if(!m_textureStates.empty()){
        const TextureSubresourceStateKey key{ &texture, mipLevel, arraySlice };
        const auto existing = m_textureStates.find(key);
        if(existing != m_textureStates.end())
            return existing.value();
    }

    const ResourceStates::Mask fallbackState = (texture.m_creationDesc.keepInitialState && texture.isRetainedSubresourceStateKnown(arraySlice, mipLevel))
        ? texture.m_creationDesc.initialState
        : ResourceStates::Unknown;
    return TextureSubresourceState{ fallbackState, false };
}

ResourceStates::Mask StateTracker::getResolvedTransientTextureState(Texture& texture, ArraySlice arraySlice, MipLevel mipLevel)const noexcept{
    return getResolvedTransientTextureSubresourceState(texture, arraySlice, mipLevel).state;
}

b8 StateTracker::isTextureSubresourceDirtyWrite(Texture& texture, ArraySlice arraySlice, MipLevel mipLevel)const noexcept{
    return getResolvedTransientTextureSubresourceState(texture, arraySlice, mipLevel).dirtyWrite;
}

void StateTracker::beginTrackingTransientTexture(Texture& texture, TextureSubresourceSet subresources, ResourceStates::Mask state){
    const TextureSubresourceSet resolvedSubresources = subresources.resolve(texture.m_creationDesc, TextureSubresourceMipResolve::Range);
    beginTrackingResolvedTransientTexture(texture, resolvedSubresources, state);
}

void StateTracker::beginTrackingResolvedTransientTexture(Texture& texture, const TextureSubresourceSet& resolvedSubresources, ResourceStates::Mask state, const b8 dirtyWrite){
    const MipLevel mipEnd = resolvedSubresources.baseMipLevel + resolvedSubresources.numMipLevels;
    const ArraySlice arrayEnd = resolvedSubresources.baseArraySlice + resolvedSubresources.numArraySlices;
    const usize subresourceCount = static_cast<usize>(resolvedSubresources.numMipLevels) * static_cast<usize>(resolvedSubresources.numArraySlices);

    ::ContainerDetail::ReserveAdditionalCapacity(m_textureStates, subresourceCount);
    if(texture.m_creationDesc.keepInitialState)
        m_hasKeepInitialStateTextures = true;
    if(subresourceCount > 4u)
        invalidateTextureCache();

    const TextureSubresourceState trackedState{ state, dirtyWrite };
    for(ArraySlice arraySlice = resolvedSubresources.baseArraySlice; arraySlice < arrayEnd; ++arraySlice){
        for(MipLevel mipLevel = resolvedSubresources.baseMipLevel; mipLevel < mipEnd; ++mipLevel){
            const TextureSubresourceStateKey key{ &texture, mipLevel, arraySlice };
            m_textureStates.insert_or_assign(key, trackedState);
            if(subresourceCount <= 4u)
                updateRecentTextureCache(key, state);
        }
    }
}

void StateTracker::markTextureSubresourcesDirtyWrite(Texture& texture, const TextureSubresourceSet& resolvedSubresources, const b8 dirtyWrite){
    if(isPermanentTexture(texture))
        return;

    const MipLevel mipEnd = resolvedSubresources.baseMipLevel + resolvedSubresources.numMipLevels;
    const ArraySlice arrayEnd = resolvedSubresources.baseArraySlice + resolvedSubresources.numArraySlices;
    const usize subresourceCount = static_cast<usize>(resolvedSubresources.numMipLevels) * static_cast<usize>(resolvedSubresources.numArraySlices);

    ::ContainerDetail::ReserveAdditionalCapacity(m_textureStates, subresourceCount);
    if(texture.m_creationDesc.keepInitialState)
        m_hasKeepInitialStateTextures = true;

    for(ArraySlice arraySlice = resolvedSubresources.baseArraySlice; arraySlice < arrayEnd; ++arraySlice){
        for(MipLevel mipLevel = resolvedSubresources.baseMipLevel; mipLevel < mipEnd; ++mipLevel){
            const TextureSubresourceStateKey key{ &texture, mipLevel, arraySlice };
            const auto existing = !m_textureStates.empty() ? m_textureStates.find(key) : m_textureStates.end();
            if(existing != m_textureStates.end())
                existing.value().dirtyWrite = dirtyWrite;
            else{
                const ResourceStates::Mask fallbackState = (texture.m_creationDesc.keepInitialState && texture.isRetainedSubresourceStateKnown(arraySlice, mipLevel))
                    ? texture.m_creationDesc.initialState
                    : ResourceStates::Unknown;
                m_textureStates.emplace(key, TextureSubresourceState{ fallbackState, dirtyWrite });
            }
        }
    }
}

void StateTracker::seedResolvedTransientTexture(Texture& texture, const TextureSubresourceSet& resolvedSubresources, ResourceStates::Mask state){
    if(isPermanentTexture(texture))
        return;

    const MipLevel mipEnd = resolvedSubresources.baseMipLevel + resolvedSubresources.numMipLevels;
    const ArraySlice arrayEnd = resolvedSubresources.baseArraySlice + resolvedSubresources.numArraySlices;
    const usize subresourceCount = static_cast<usize>(resolvedSubresources.numMipLevels) * static_cast<usize>(resolvedSubresources.numArraySlices);

    ::ContainerDetail::ReserveAdditionalCapacity(m_textureStates, subresourceCount);
    if(texture.m_creationDesc.keepInitialState)
        m_hasKeepInitialStateTextures = true;
    if(subresourceCount != 0u)
        invalidateTextureCache();

    const TextureSubresourceState trackedState{ state, false };
    for(ArraySlice arraySlice = resolvedSubresources.baseArraySlice; arraySlice < arrayEnd; ++arraySlice){
        for(MipLevel mipLevel = resolvedSubresources.baseMipLevel; mipLevel < mipEnd; ++mipLevel){
            const TextureSubresourceStateKey key{ &texture, mipLevel, arraySlice };
            m_textureStates.emplace(key, trackedState);
        }
    }
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


void CommandList::setEnableUavBarriersForTexture(Texture* texture, b8 enableBarriers){
    if(!texture)
        return;
    constexpr TStringView s_OperationName = FOUNDATION_TEXT("set texture UAV-barrier policy");
    if(!validateCommandRecordingScope(s_OperationName))
        return;
    if(!isTextureReadyForCommandQueue(texture)){
        rejectCommandRecording(s_OperationName, s_TextureNotReadyForQueueReason);
        return;
    }
    m_stateTracker.setEnableUavBarriersForTexture(*texture, enableBarriers);
}

void CommandList::setEnableUavBarriersForBuffer(Buffer* buffer, b8 enableBarriers){
    if(!buffer)
        return;
    constexpr TStringView s_OperationName = FOUNDATION_TEXT("set buffer UAV-barrier policy");
    if(!validateCommandRecordingScope(s_OperationName))
        return;
    if(!isBufferReadyForCommandQueue(buffer)){
        rejectCommandRecording(s_OperationName, s_BufferNotReadyForQueueReason);
        return;
    }
    m_stateTracker.setEnableUavBarriersForBuffer(*buffer, enableBarriers);
}

void CommandList::setEnableAutomaticBarriers(const b8 enable){
    if(!validateCommandRecordingScope(FOUNDATION_TEXT("set automatic-barrier policy")))
        return;
    m_enableAutomaticBarriers = enable;
    if(enable && !m_renderPassActive && (!m_pendingImageBarriers.empty() || !m_pendingBufferBarriers.empty()))
        commitBarriers();
}

b8 CommandList::resolveTrackedTextureSubresources(Texture* const texture, TextureSubresourceSet subresources, const ResourceStates::Mask stateBits, const TStringView operationName, TextureSubresourceSet& outResolvedSubresources){
    if(!texture)
        return false;
    if(!validateCommandRecordingScope(operationName))
        return false;
    if(stateBits == ResourceStates::Unknown){
        rejectCommandRecording(operationName, VulkanStateTrackingDetail::s_InitialStateUnknownReason);
        return false;
    }
    if(!validateTextureForGpuState(texture, stateBits, operationName))
        return false;

    outResolvedSubresources = subresources.resolve(texture->m_creationDesc, TextureSubresourceMipResolve::Range);
    if(!VulkanDetail::IsTextureSubresourceRangeValid(outResolvedSubresources)){
        rejectCommandRecording(operationName, VulkanStateTrackingDetail::s_SubresourceRangeOutsideTextureReason);
        return false;
    }
    return true;
}

void CommandList::beginTrackingTextureState(Texture* texture, TextureSubresourceSet subresources, ResourceStates::Mask stateBits){
    TextureSubresourceSet resolvedSubresources{};
    if(!resolveTrackedTextureSubresources(texture, subresources, stateBits, FOUNDATION_TEXT("begin tracking texture state"), resolvedSubresources))
        return;

    m_stateTracker.beginTrackingTexture(*texture, resolvedSubresources, stateBits);
    retainResource(texture);
}

void CommandList::seedTextureState(Texture* texture, TextureSubresourceSet subresources, ResourceStates::Mask stateBits){
    TextureSubresourceSet resolvedSubresources{};
    if(!resolveTrackedTextureSubresources(texture, subresources, stateBits, FOUNDATION_TEXT("seed texture state"), resolvedSubresources))
        return;

    m_stateTracker.seedResolvedTransientTexture(*texture, resolvedSubresources, stateBits);
    retainResource(texture);
}

ResourceStates::Mask CommandList::getTextureSubresourceState(Texture* texture, ArraySlice arraySlice, MipLevel mipLevel)noexcept{
    const GraphPublicationReadOwnership ownership(*this);
    if(!ownership.m_readable)
        return ResourceStates::Unknown;
    return m_stateTracker.getTextureState(texture, arraySlice, mipLevel);
}

ResourceStates::Mask CommandList::getPermanentTextureState(Texture* texture)const noexcept{
    const GraphPublicationReadOwnership ownership(*this);
    if(!ownership.m_readable)
        return ResourceStates::Unknown;
    return m_stateTracker.getPermanentTextureState(texture);
}

ResourceStates::Mask CommandList::getPermanentBufferState(Buffer* buffer)const noexcept{
    const GraphPublicationReadOwnership ownership(*this);
    if(!ownership.m_readable)
        return ResourceStates::Unknown;
    return m_stateTracker.getPermanentBufferState(buffer);
}

b8 CommandList::hasExplicitTextureSubresourceState(Texture* const texture, const ArraySlice arraySlice, const MipLevel mipLevel)const noexcept{
    const GraphPublicationReadOwnership ownership(*this);
    if(!ownership.m_readable)
        return false;
    return m_stateTracker.hasExplicitTextureSubresourceState(texture, arraySlice, mipLevel);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

