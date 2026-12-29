// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include <core/graphics/vulkan/backend.h>
#include <core/graphics/vulkan/arena_names.h>
#include "state_tracking_detail.h"

#include <core/common/log.h>

#include <global/containers.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace VulkanStateTrackingDetail{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


ResourceStates::Mask NormalizeOwnershipState(const ResourceStates::Mask state)noexcept{
    return state != ResourceStates::Unknown ? state : ResourceStates::Common;
}

VkImageMemoryBarrier2 BuildTextureOwnershipBarrier(
    const VkImage image,
    const VkImageAspectFlags aspectMask,
    const TextureSubresourceSet& subresources,
    const ResourceStates::Mask state,
    const u32 sourceQueueFamily,
    const u32 destinationQueueFamily,
    const b8 rayTracingStageAvailable,
    const b8 isRelease
)noexcept{
    const ResourceStates::Mask resolvedState = NormalizeOwnershipState(state);
    auto barrier = BuildTextureStateBarrier(image, aspectMask, subresources, resolvedState, resolvedState, rayTracingStageAvailable);
    barrier.srcQueueFamilyIndex = sourceQueueFamily;
    barrier.dstQueueFamilyIndex = destinationQueueFamily;
    if(isRelease){
        barrier.dstStageMask = VK_PIPELINE_STAGE_2_NONE;
        barrier.dstAccessMask = 0u;
    }
    else{
        barrier.srcStageMask = VK_PIPELINE_STAGE_2_NONE;
        barrier.srcAccessMask = 0u;
    }
    return barrier;
}

VkBufferMemoryBarrier2 BuildBufferOwnershipBarrier(const VkBuffer buffer, const ResourceStates::Mask state, const u32 sourceQueueFamily, const u32 destinationQueueFamily, const b8 rayTracingStageAvailable, const b8 isRelease, const BufferRange range)noexcept{
    const ResourceStates::Mask resolvedState = NormalizeOwnershipState(state);
    auto barrier = VulkanDetail::MakeVkStruct<VkBufferMemoryBarrier2>(VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER_2);
    const VkPipelineStageFlags2 activeStages = VulkanDetail::GetVkPipelineStageFlags(resolvedState, rayTracingStageAvailable);
    const VkAccessFlags2 activeAccess = VulkanDetail::GetVkAccessFlags(resolvedState);
    barrier.srcStageMask = isRelease ? activeStages : VK_PIPELINE_STAGE_2_NONE;
    barrier.srcAccessMask = isRelease ? activeAccess : 0u;
    barrier.dstStageMask = isRelease ? VK_PIPELINE_STAGE_2_NONE : activeStages;
    barrier.dstAccessMask = isRelease ? 0u : activeAccess;
    barrier.srcQueueFamilyIndex = sourceQueueFamily;
    barrier.dstQueueFamilyIndex = destinationQueueFamily;
    barrier.buffer = buffer;
    barrier.offset = range.byteOffset;
    barrier.size = range.byteSize;
    return barrier;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


void CommandList::releaseTextureOwnership(Texture* textureResource, TextureSubresourceSet subresources, const GpuPhysicalQueueId destinationQueue){
    if(!textureResource)
        return;
    if(!validateCommandRecordingScope(s_ReleaseTextureOwnershipOperation))
        return;

    Texture& texture = *textureResource;
    if(!isTextureReadyForCommandQueue(&texture)){
        rejectCommandRecording(s_ReleaseTextureOwnershipOperation, s_TextureNotReadyForQueueReason);
        return;
    }
    if(m_stateTracker.isPermanentTexture(texture)){
        rejectCommandRecording(s_ReleaseTextureOwnershipOperation, FOUNDATION_TEXT("permanently tracked textures cannot transfer ownership"));
        return;
    }
    if(texture.m_imageInfo.sharingMode == VK_SHARING_MODE_CONCURRENT){
        rejectCommandRecording(s_ReleaseTextureOwnershipOperation, FOUNDATION_TEXT("concurrently shared textures do not have exclusive ownership"));
        return;
    }

    const TextureSubresourceSet resolvedSubresources = subresources.resolve(texture.m_creationDesc, TextureSubresourceMipResolve::Range);
    if(!VulkanDetail::IsTextureSubresourceRangeValid(resolvedSubresources)){
        rejectCommandRecording(s_ReleaseTextureOwnershipOperation, VulkanStateTrackingDetail::s_SubresourceRangeOutsideTextureReason);
        return;
    }

    if(!m_device.getQueue(destinationQueue)){
        rejectCommandRecording(s_ReleaseTextureOwnershipOperation, VulkanStateTrackingDetail::s_DestinationQueueUnavailableReason);
        return;
    }

    const MipLevel mipEnd = resolvedSubresources.baseMipLevel + resolvedSubresources.numMipLevels;
    const ArraySlice arrayEnd = resolvedSubresources.baseArraySlice + resolvedSubresources.numArraySlices;

    for(ArraySlice arraySlice = resolvedSubresources.baseArraySlice; arraySlice < arrayEnd; ++arraySlice){
        for(MipLevel mipLevel = resolvedSubresources.baseMipLevel; mipLevel < mipEnd; ++mipLevel){
            const ResourceStates::Mask state = m_stateTracker.getTextureState(&texture, arraySlice, mipLevel);
            if(state == ResourceStates::Unknown){
                rejectCommandRecording(s_ReleaseTextureOwnershipOperation, FOUNDATION_TEXT("final resource state is unknown"));
                return;
            }
            const TextureSubresourceStateKey key{ &texture, mipLevel, arraySlice };
            const auto existing = m_textureOwnershipReleaseDestinations.find(key);
            if(existing != m_textureOwnershipReleaseDestinations.end() && existing.value() != destinationQueue){
                rejectCommandRecording(s_ReleaseTextureOwnershipOperation, FOUNDATION_TEXT("subresource already targets a conflicting destination queue"));
                return;
            }
        }
    }

    for(ArraySlice arraySlice = resolvedSubresources.baseArraySlice; arraySlice < arrayEnd; ++arraySlice){
        for(MipLevel mipLevel = resolvedSubresources.baseMipLevel; mipLevel < mipEnd; ++mipLevel){
            const ResourceStates::Mask state = m_stateTracker.getTextureState(&texture, arraySlice, mipLevel);
            m_stateTracker.beginTrackingTexture(texture, TextureSubresourceSet(mipLevel, 1u, arraySlice, 1u), state);
            m_textureOwnershipReleaseDestinations.insert_or_assign(TextureSubresourceStateKey{ &texture, mipLevel, arraySlice }, destinationQueue);
        }
    }
    retainResource(&texture);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

