// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "texture_clear_pattern.h"

#include <core/graphics/vulkan/backend.h>

#include <global/binary.h>
#include <global/simd/vector.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_texture_clear{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


static constexpr TStringView s_RequestedAspectMissingReason = FOUNDATION_TEXT("requested aspect is not present in the texture format");
static constexpr TStringView s_ClearRectOutsideRenderAreaReason = FOUNDATION_TEXT("clear rect is outside the active render area");


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] static f32 SaturateDepthClearValue(const f32 depth)noexcept{
    const SIMDVectorSingle depthVec = VectorReplicate(depth);
    const SIMDVectorSingle clampedLow = VectorSelect(depthVec, VectorZero(), VectorLess(depthVec, VectorZero()));
    const SIMDVectorSingle one = VectorSplatOne();
    return VectorGetX(VectorSelect(clampedLow, one, VectorGreater(clampedLow, one)));
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


void CommandList::clearDepthStencilTexture(Texture& texture, TextureSubresourceSet subresources, b8 clearDepth, f32 depth, b8 clearStencil, u8 stencil){
    if(!publicCommandStateAccessible())
        return;
    if(!clearDepth && !clearStencil)
        return;
    constexpr TStringView s_OperationName = FOUNDATION_TEXT("clear depth/stencil texture");
    if(&texture.m_context != &m_context || texture.m_image == VK_NULL_HANDLE){
        rejectCommandRecording(s_OperationName, VulkanTextureDetail::s_TextureNotLiveResourceReason);
        return;
    }
    const VkImageUsageFlags requiredUsage = m_renderPassActive ? VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT : VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    if(!isTextureReadyForCommandQueue(&texture, requiredUsage)){
        rejectCommandRecording(s_OperationName, VulkanTextureDetail::s_TextureNotReadyForNativeClearReason);
        return;
    }
    if(!VulkanTextureDetail::TextureDepthStencilClearAspectsAreValid(texture.m_aspectMask, clearDepth, clearStencil)){
        rejectCommandRecording(s_OperationName, __hidden_texture_clear::s_RequestedAspectMissingReason);
        return;
    }

    const TextureSubresourceSet resolvedSubresources = subresources.resolve(texture.m_creationDesc, TextureSubresourceMipResolve::Range);
    if(!VulkanDetail::IsTextureSubresourceRangeValid(resolvedSubresources)){
        rejectCommandRecording(s_OperationName, VulkanTextureDetail::s_ClearSubresourceRangeInvalidReason);
        return;
    }

    const f32 clearDepthValue = clearDepth ? __hidden_texture_clear::SaturateDepthClearValue(depth) : 0.0f;

    VkClearDepthStencilValue clearValue{};
    clearValue.depth = clearDepthValue;
    clearValue.stencil = stencil;

    if(m_renderPassActive){
        const Rect fullRect(0, Limit<i32>::s_Max, 0, Limit<i32>::s_Max);
        if(clearActiveRenderPassDepthStencilTextureRect(texture, resolvedSubresources, fullRect, clearDepth, clearDepthValue, clearStencil, stencil))
            retainResource(&texture);
        return;
    }
    if(!recordAndValidateCommandCapability(GpuQueueCapability::Graphics, s_OperationName))
        return;

    VkImageAspectFlags aspectMask = 0;
    if(clearDepth)
        aspectMask |= VK_IMAGE_ASPECT_DEPTH_BIT;
    if(clearStencil)
        aspectMask |= VK_IMAGE_ASPECT_STENCIL_BIT;

    setCopyDestTextureState(texture, resolvedSubresources);
    if(m_commandRecordingFailed)
        return;
    if(texture.m_creationDesc.dimension != TextureDimension::Texture3D && resolvedSubresources.numArraySlices > 1u){
        Alloc::ScratchArena scratchArena(VulkanArenaScope::s_TextureClearArena);
        Vector<VkImageSubresourceRange, Alloc::ScratchArena> ranges(resolvedSubresources.numArraySlices, scratchArena);
        VulkanTextureDetail::BuildArrayLayerImageSubresourceRanges(resolvedSubresources, aspectMask, ranges);
        m_context.deviceDispatch.vkCmdClearDepthStencilImage(m_currentCmdBuf->m_cmdBuf, texture.m_image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &clearValue, static_cast<u32>(ranges.size()), ranges.data());
    }
    else{
        const VkImageSubresourceRange range = VulkanDetail::BuildImageSubresourceRange(resolvedSubresources, aspectMask);
        m_context.deviceDispatch.vkCmdClearDepthStencilImage(m_currentCmdBuf->m_cmdBuf, texture.m_image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &clearValue, 1u, &range);
    }
    retainResource(&texture);
}

void CommandList::clearDepthStencilTextureBox(Texture& texture, TextureSubresourceSet subresources, const Box& box, const b8 clearDepth, const f32 depth, const b8 clearStencil, const u8 stencil){
    if(!publicCommandStateAccessible())
        return;
    if(!clearDepth && !clearStencil)
        return;
    if(VulkanTextureDetail::TextureClearBoxEmpty(box))
        return;
    constexpr TStringView s_OperationName = FOUNDATION_TEXT("clear depth/stencil texture box");
    if(&texture.m_context != &m_context || texture.m_image == VK_NULL_HANDLE){
        rejectCommandRecording(s_OperationName, VulkanTextureDetail::s_TextureNotLiveResourceReason);
        return;
    }
    const TextureDesc& desc = texture.m_creationDesc;
    if(!VulkanTextureDetail::TextureDepthStencilClearAspectsAreValid(texture.m_aspectMask, clearDepth, clearStencil)){
        rejectCommandRecording(s_OperationName, __hidden_texture_clear::s_RequestedAspectMissingReason);
        return;
    }

    const TextureSubresourceSet resolvedSubresources = subresources.resolve(desc, TextureSubresourceMipResolve::Range);
    if(!VulkanDetail::IsTextureSubresourceRangeValid(resolvedSubresources)){
        rejectCommandRecording(s_OperationName, VulkanTextureDetail::s_ClearSubresourceRangeInvalidReason);
        return;
    }

    if(VulkanTextureDetail::TextureClearBoxFullyCoversSubresources(desc, resolvedSubresources, box)){
        clearDepthStencilTexture(texture, resolvedSubresources, clearDepth, depth, clearStencil, stencil);
        return;
    }

    const Box baseResolvedBox = VulkanTextureDetail::ResolveTextureClearBox(desc, resolvedSubresources.baseMipLevel, box);
    if(VulkanTextureDetail::TextureClearBoxEmpty(baseResolvedBox))
        return;
    const VkImageUsageFlags requiredUsage = m_renderPassActive ? VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT : VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    if(!isTextureReadyForCommandQueue(&texture, requiredUsage)){
        rejectCommandRecording(s_OperationName, VulkanTextureDetail::s_TextureNotReadyForNativeClearReason);
        return;
    }
    const f32 clearDepthValue = clearDepth ? __hidden_texture_clear::SaturateDepthClearValue(depth) : 0.0f;
    if(!m_renderPassActive && desc.sampleCount != 1u){
        rejectCommandRecording(s_OperationName, VulkanTextureDetail::s_BoundedMultisampledClearInactiveReason);
        return;
    }
    if(m_renderPassActive){
        const VkExtent3D mipExtent = VulkanDetail::GetTextureMipExtent(desc, resolvedSubresources.baseMipLevel);
        if(baseResolvedBox.minZ != 0 || baseResolvedBox.maxZ != static_cast<i32>(mipExtent.depth)){
            rejectCommandRecording(s_OperationName, VulkanTextureDetail::s_BoundedClearDepthReason);
            return;
        }

        const Rect rect(baseResolvedBox.minX, baseResolvedBox.maxX, baseResolvedBox.minY, baseResolvedBox.maxY);
        if(clearActiveRenderPassDepthStencilTextureRect(texture, resolvedSubresources, rect, clearDepth, clearDepthValue, clearStencil, stencil))
            retainResource(&texture);
        return;
    }
    if(desc.dimension == TextureDimension::Texture3D){
        rejectCommandRecording(s_OperationName, FOUNDATION_TEXT("bounded clears do not support 3D depth/stencil textures"));
        return;
    }

    const auto depthPattern = clearDepth ? VulkanTextureDetail::BuildTextureDepthClearPattern(desc.format, clearDepthValue) : Expected<VulkanTextureDetail::TextureClearPattern<VulkanTextureDetail::s_TextureClearDepthPatternBytes>>{};
    if(!depthPattern){
        rejectCommandRecording(s_OperationName, FOUNDATION_TEXT("depth clear pattern is unsupported for the texture format"));
        return;
    }
    const auto stencilPattern = clearStencil ? VulkanTextureDetail::BuildTextureStencilClearPattern(desc.format, stencil) : Expected<VulkanTextureDetail::TextureClearPattern<VulkanTextureDetail::s_TextureClearStencilPatternBytes>>{};
    if(!stencilPattern){
        rejectCommandRecording(s_OperationName, FOUNDATION_TEXT("stencil clear pattern is unsupported for the texture format"));
        return;
    }

    struct MipClearPlan{
        Box resolvedBox;
        VulkanTextureDetail::TextureClearUploadLayout depthLayout;
        VulkanTextureDetail::TextureClearUploadLayout stencilLayout;
    };
    Alloc::ScratchArena scratchArena(VulkanArenaScope::s_TextureClearArena);
    Vector<MipClearPlan, Alloc::ScratchArena> mipClearPlans(resolvedSubresources.numMipLevels, scratchArena);
    const MipLevel mipEnd = resolvedSubresources.baseMipLevel + resolvedSubresources.numMipLevels;
    const u64 arrayLayerCount = static_cast<u64>(resolvedSubresources.numArraySlices);
    u32 mipPlanIndex = 0u;
    for(MipLevel mipLevel = resolvedSubresources.baseMipLevel; mipLevel < mipEnd; ++mipLevel, ++mipPlanIndex){
        MipClearPlan& mipPlan = mipClearPlans[mipPlanIndex];
        mipPlan.resolvedBox = VulkanTextureDetail::ResolveTextureClearBox(desc, mipLevel, box);
        if(VulkanTextureDetail::TextureClearBoxEmpty(mipPlan.resolvedBox))
            continue;

        const VkExtent3D mipExtent = VulkanDetail::GetTextureMipExtent(desc, mipLevel);
        if(mipPlan.resolvedBox.minZ != 0 || mipPlan.resolvedBox.maxZ != static_cast<i32>(mipExtent.depth)){
            rejectCommandRecording(s_OperationName, FOUNDATION_TEXT("bounded clears require full attachment depth"));
            return;
        }

        const u64 texelCount = static_cast<u64>(mipPlan.resolvedBox.width()) * mipPlan.resolvedBox.height();
        if(clearDepth){
            const auto layout = VulkanTextureDetail::BuildTextureClearUploadLayout(texelCount, depthPattern->byteCount, arrayLayerCount);
            if(!layout){
                rejectCommandRecording(s_OperationName, VulkanTextureDetail::s_ClearUploadLayoutUnaddressableReason);
                return;
            }
            mipPlan.depthLayout = *layout;
        }
        if(clearStencil){
            const auto layout = VulkanTextureDetail::BuildTextureClearUploadLayout(texelCount, stencilPattern->byteCount, arrayLayerCount);
            if(!layout){
                rejectCommandRecording(s_OperationName, VulkanTextureDetail::s_ClearUploadLayoutUnaddressableReason);
                return;
            }
            mipPlan.stencilLayout = *layout;
        }
    }

    if(!recordAndValidateCommandCapability(GpuQueueCapability::Graphics, FOUNDATION_TEXT("clear depth/stencil texture box through staging")))
        return;

    setCopyDestTextureState(texture, resolvedSubresources);
    if(m_commandRecordingFailed)
        return;

    const auto copyAspect = [&](const VkImageAspectFlagBits aspect, const Span<const u8> clearPattern) -> b8 {
        u32 planIndex = 0u;
        for(MipLevel mipLevel = resolvedSubresources.baseMipLevel; mipLevel < mipEnd; ++mipLevel, ++planIndex){
            const MipClearPlan& mipPlan = mipClearPlans[planIndex];
            if(VulkanTextureDetail::TextureClearBoxEmpty(mipPlan.resolvedBox))
                continue;

            const VulkanTextureDetail::TextureClearUploadLayout& uploadLayout = aspect == VK_IMAGE_ASPECT_DEPTH_BIT ? mipPlan.depthLayout : mipPlan.stencilLayout;
            const auto staging = prepareUploadStaging(uploadLayout.clearByteCount, FOUNDATION_TEXT("clearDepthStencilTextureBox"), uploadLayout.stagingAlignment);
            if(!staging){
                rejectCommandRecording(s_OperationName, s_StagingAllocationFailedReason);
                return false;
            }
            Buffer& stagingBuffer = *staging->buffer;
            const u64 stagingOffset = staging->offset;
            void* const stagingBytes = staging->cpuAddress;
            if(!VulkanTextureDetail::TextureClearStagingRangeValid(stagingBytes, stagingOffset, stagingBuffer.m_creationDesc.byteSize, uploadLayout)){
                rejectCommandRecording(s_OperationName, VulkanTextureDetail::s_ClearStagingRangeInvalidReason);
                return false;
            }
            FillRepeatingBytes(uploadLayout.clearByteCount, clearPattern, stagingBytes);

            Vector<VkBufferImageCopy, Alloc::ScratchArena> regions(resolvedSubresources.numArraySlices, scratchArena);
            VulkanTextureDetail::BuildArrayLayerBufferImageCopies(resolvedSubresources, aspect, mipLevel, mipPlan.resolvedBox, stagingOffset, uploadLayout, regions);
            if(!regions.empty())
                m_context.deviceDispatch.vkCmdCopyBufferToImage(m_currentCmdBuf->m_cmdBuf, stagingBuffer.m_buffer, texture.m_image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, static_cast<u32>(regions.size()), regions.data());

            retainStagingBuffer(stagingBuffer);
        }

        return true;
    };

    if(clearDepth && !copyAspect(VK_IMAGE_ASPECT_DEPTH_BIT, depthPattern->span()))
        return;
    if(clearStencil && !copyAspect(VK_IMAGE_ASPECT_STENCIL_BIT, stencilPattern->span()))
        return;

    retainResource(&texture);
}

b8 CommandList::clearActiveRenderPassColorTextureRect(Texture& texture, const TextureSubresourceSet& resolvedSubresources, const Rect& rect, const VkClearColorValue& clearValue){
    constexpr TStringView s_OperationName = FOUNDATION_TEXT("clear color attachment");
    if(!m_renderPassActive || !m_renderPassFramebuffer){
        rejectCommandRecording(s_OperationName, FOUNDATION_TEXT("active rendering with a color attachment is required"));
        return false;
    }

    const auto clearTarget = VulkanTextureDetail::FindTextureColorAttachmentClearTarget(texture, resolvedSubresources, m_renderPassFramebuffer->getDescription());
    if(!clearTarget){
        rejectCommandRecording(s_OperationName, FOUNDATION_TEXT("requested subresources are not active color attachments"));
        return false;
    }

    const Rect resolvedRect = VulkanTextureDetail::ResolveTextureClearRect(texture.m_creationDesc, resolvedSubresources.baseMipLevel, rect);
    if(VulkanTextureDetail::TextureClearRectEmpty(resolvedRect))
        return true;
    if(clearTarget->isReadOnly){
        rejectCommandRecording(s_OperationName, FOUNDATION_TEXT("active color attachment is read-only"));
        return false;
    }

    VkClearAttachment clearAttachment{};
    clearAttachment.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    clearAttachment.colorAttachment = clearTarget->colorAttachmentIndex;
    clearAttachment.clearValue.color = clearValue;

    const VkClearRect clearRect = VulkanTextureDetail::BuildTextureAttachmentClearRect(resolvedSubresources, clearTarget->resolvedSubresources, resolvedRect);
    if(!VulkanTextureDetail::TextureAttachmentClearRectContainedByFramebuffer(clearRect, m_renderPassFramebuffer->getFramebufferInfo())){
        rejectCommandRecording(s_OperationName, __hidden_texture_clear::s_ClearRectOutsideRenderAreaReason);
        return false;
    }
    if(!recordAndValidateCommandCapability(GpuQueueCapability::Graphics, s_OperationName))
        return false;

    m_context.deviceDispatch.vkCmdClearAttachments(m_currentCmdBuf->m_cmdBuf, 1u, &clearAttachment, 1u, &clearRect);
    return true;
}

b8 CommandList::clearActiveRenderPassDepthStencilTextureRect(Texture& texture, const TextureSubresourceSet& resolvedSubresources, const Rect& rect, const b8 clearDepth, const f32 depth, const b8 clearStencil, const u8 stencil){
    constexpr TStringView s_OperationName = FOUNDATION_TEXT("clear depth/stencil attachment");
    if(!m_renderPassActive || !m_renderPassFramebuffer){
        rejectCommandRecording(s_OperationName, FOUNDATION_TEXT("active rendering with a depth/stencil attachment is required"));
        return false;
    }

    const FramebufferDesc& fbDesc = m_renderPassFramebuffer->getDescription();
    const FramebufferAttachment& attachment = fbDesc.depthAttachment;
    if(attachment.texture != &texture){
        rejectCommandRecording(s_OperationName, FOUNDATION_TEXT("texture is not the active depth/stencil attachment"));
        return false;
    }
    if(attachment.isReadOnly){
        rejectCommandRecording(s_OperationName, FOUNDATION_TEXT("active depth/stencil attachment is read-only"));
        return false;
    }

    const auto resolvedAttachmentSubresources = VulkanTextureDetail::ResolveTextureAttachmentClearSubresources(texture, attachment, resolvedSubresources);
    if(!resolvedAttachmentSubresources){
        rejectCommandRecording(s_OperationName, FOUNDATION_TEXT("requested subresources are not active depth/stencil attachments"));
        return false;
    }

    const Rect resolvedRect = VulkanTextureDetail::ResolveTextureClearRect(texture.m_creationDesc, resolvedSubresources.baseMipLevel, rect);
    if(VulkanTextureDetail::TextureClearRectEmpty(resolvedRect))
        return true;

    VkClearAttachment clearAttachment{};
    if(clearDepth)
        clearAttachment.aspectMask |= VK_IMAGE_ASPECT_DEPTH_BIT;
    if(clearStencil)
        clearAttachment.aspectMask |= VK_IMAGE_ASPECT_STENCIL_BIT;
    clearAttachment.clearValue.depthStencil.depth = depth;
    clearAttachment.clearValue.depthStencil.stencil = stencil;

    const VkClearRect clearRect = VulkanTextureDetail::BuildTextureAttachmentClearRect(resolvedSubresources, *resolvedAttachmentSubresources, resolvedRect);
    if(!VulkanTextureDetail::TextureAttachmentClearRectContainedByFramebuffer(clearRect, m_renderPassFramebuffer->getFramebufferInfo())){
        rejectCommandRecording(s_OperationName, __hidden_texture_clear::s_ClearRectOutsideRenderAreaReason);
        return false;
    }
    if(!recordAndValidateCommandCapability(GpuQueueCapability::Graphics, s_OperationName))
        return false;

    m_context.deviceDispatch.vkCmdClearAttachments(m_currentCmdBuf->m_cmdBuf, 1u, &clearAttachment, 1u, &clearRect);
    return true;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

