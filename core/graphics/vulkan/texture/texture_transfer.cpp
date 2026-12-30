// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "texture_image_policy.h"
#include "texture_shape_policy.h"
#include "texture_copy_contract.h"
#include "texture_resource_detail.h"

#include <core/graphics/vulkan/backend.h>
#include <core/graphics/vulkan/arena_names.h>
#include <core/graphics/rhi/texture_upload_layout.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_texture_transfer{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


static constexpr TStringView s_TexturesNotOwnedReason = FOUNDATION_TEXT("source and destination textures must belong to this device");
static constexpr TStringView s_NativeImageNullReason = FOUNDATION_TEXT("source and destination native image handles must be non-null");
static constexpr TStringView s_NativeImageNotDistinctReason = FOUNDATION_TEXT("source and destination must be distinct native images");


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] inline b8 ResolveMipExtentsMatch(const TextureDesc& destinationDesc, const TextureSubresourceSet& destinationSubresources, const TextureDesc& sourceDesc, const TextureSubresourceSet& sourceSubresources)noexcept{
    for(MipLevel mipOffset = 0u; mipOffset < sourceSubresources.numMipLevels; ++mipOffset){
        const VkExtent3D sourceExtent = VulkanDetail::GetTextureMipExtent(sourceDesc, sourceSubresources.baseMipLevel + mipOffset);
        const VkExtent3D destinationExtent = VulkanDetail::GetTextureMipExtent(destinationDesc, destinationSubresources.baseMipLevel + mipOffset);
        if(sourceExtent.width != destinationExtent.width || sourceExtent.height != destinationExtent.height || sourceExtent.depth != destinationExtent.depth)
            return false;
    }
    return true;
}

[[nodiscard]] inline Expected<VulkanDetail::TextureUploadPlan, TStringView> ResolveTextureUploadPlan(
    const TextureDesc& desc,
    const u32 arraySlice,
    const u32 mipLevel,
    const usize rowPitch,
    const usize depthPitch,
    const TextureUploadAspect::Enum aspect
)noexcept{
    const auto layout = ResolveTextureUploadLayout(desc, arraySlice, mipLevel, rowPitch, depthPitch, aspect);
    if(!layout)
        return MakeUnexpected(layout.error());

    VkImageAspectFlags aspectMask = 0u;
    switch(layout->aspect){
    case TextureUploadAspect::Color:
        aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        break;
    case TextureUploadAspect::Depth:
        aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
        break;
    case TextureUploadAspect::Stencil:
        aspectMask = VK_IMAGE_ASPECT_STENCIL_BIT;
        break;
    default:
        return MakeUnexpected(TStringView(FOUNDATION_TEXT("invalid texture upload aspect")));
    }

    const auto alignment = VulkanDetail::TryComputeUploadSuballocationAlignment(aspectMask == VK_IMAGE_ASPECT_COLOR_BIT ? layout->bytesPerBlock : static_cast<u32>(sizeof(u32)));
    if(!alignment)
        return MakeUnexpected(TStringView(FOUNDATION_TEXT("upload buffer offset alignment overflows")));

    VulkanDetail::TextureUploadPlan plan;
    plan.region.bufferRowLength = layout->bufferRowLength;
    plan.region.bufferImageHeight = layout->bufferImageHeight;
    plan.region.imageSubresource = VulkanDetail::BuildImageSubresourceLayers(aspectMask, mipLevel, arraySlice);
    plan.region.imageExtent = { layout->slice.width, layout->slice.height, layout->slice.depth };
    plan.requiredBytes = layout->requiredBytes;
    plan.alignment = *alignment;
    return plan;
}

[[nodiscard]] inline b8 IsValidTextureUploadRange(const VulkanDetail::TextureUploadPlan& plan, const BufferDesc& buffer, const u64 offset)noexcept{
    return (offset % plan.alignment) == 0u && VulkanDetail::IsBufferRangeInBounds(buffer, offset, plan.requiredBytes);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


u8 Texture::queryTransferCapabilities()const noexcept{
    const u8 cached = m_transferCapabilityCache.load(MemoryOrder::acquire);
    if((cached & s_TransferCapInitialized) != 0u)
        return cached;

    u8 flags = s_TransferCapInitialized;
    VkFormatProperties formatProperties{};
    m_context.instanceDispatch.vkGetPhysicalDeviceFormatProperties(m_context.physicalDevice, m_imageInfo.format, &formatProperties);
    constexpr VkFormatFeatureFlags s_TransferFeatures = VK_FORMAT_FEATURE_TRANSFER_SRC_BIT | VK_FORMAT_FEATURE_TRANSFER_DST_BIT;
    constexpr VkFormatFeatureFlags s_ResolveFeatures = s_TransferFeatures | VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT;
    if((formatProperties.optimalTilingFeatures & s_TransferFeatures) == s_TransferFeatures)
        flags |= s_TransferCapOptimalTransfer;
    if((formatProperties.optimalTilingFeatures & s_ResolveFeatures) == s_ResolveFeatures)
        flags |= s_TransferCapOptimalResolve;

    VkImageFormatProperties imageProperties{};
    if(
        m_context.instanceDispatch.vkGetPhysicalDeviceImageFormatProperties(m_context.physicalDevice, m_imageInfo.format, m_imageInfo.imageType, m_imageInfo.tiling, m_imageInfo.usage, m_imageInfo.flags, &imageProperties) == VK_SUCCESS
        && VulkanTextureDetail::IsTextureImageWithinFormatLimits(m_imageInfo, imageProperties)
    ){
        flags |= s_TransferCapWithinFormatLimits;
    }

    m_transferCapabilityCache.store(flags, MemoryOrder::release);
    return flags;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


void CommandList::copyTexture(Texture& dest, Texture& src, const TextureSlice& destSlice, const TextureSlice& srcSlice){
    constexpr TStringView s_OperationName = FOUNDATION_TEXT("copy texture");
    if(!validateTextureTransferResources(dest, src, ResourceStates::CopyDest, ResourceStates::CopySource, s_OperationName))
        return;

    const auto contract = VulkanTextureDetail::ResolveTextureCopyContract(src.m_creationDesc, srcSlice, dest.m_creationDesc, destSlice);
    if(!contract){
        rejectCommandRecording(s_OperationName, FOUNDATION_TEXT("source and destination slices violate the image-copy contract"));
        return;
    }
    FOUNDATION_ASSERT(
        src.m_aspectMask == contract->aspectMask
        && dest.m_aspectMask == contract->aspectMask
        && src.m_formatLayout.blockWidth == contract->formatLayout.blockWidth
        && src.m_formatLayout.blockHeight == contract->formatLayout.blockHeight
        && src.m_formatLayout.bytesPerBlock == contract->formatLayout.bytesPerBlock
        && dest.m_formatLayout.blockWidth == contract->formatLayout.blockWidth
        && dest.m_formatLayout.blockHeight == contract->formatLayout.blockHeight
        && dest.m_formatLayout.bytesPerBlock == contract->formatLayout.bytesPerBlock
    );
    FOUNDATION_ASSERT(
        VulkanTextureDetail::TextureImagePolicy::IsTextureImageInfoConsistent(src.m_creationDesc, src.m_imageInfo)
        && VulkanTextureDetail::TextureImagePolicy::IsTextureImageInfoConsistent(dest.m_creationDesc, dest.m_imageInfo)
        && src.m_imageInfo.imageType == contract->imageType
        && dest.m_imageInfo.imageType == contract->imageType
    );
    FOUNDATION_ASSERT((src.m_imageInfo.usage & VK_IMAGE_USAGE_TRANSFER_SRC_BIT) != 0u && (dest.m_imageInfo.usage & VK_IMAGE_USAGE_TRANSFER_DST_BIT) != 0u);

    const u8 srcCapabilities = src.queryTransferCapabilities();
    if((srcCapabilities & Texture::s_TransferCapOptimalTransfer) == 0u){
        rejectCommandRecording(s_OperationName, FOUNDATION_TEXT("native format lacks optimal-tiling transfer support"));
        return;
    }

    const u8 dstCapabilities = dest.queryTransferCapabilities();
    if((srcCapabilities & Texture::s_TransferCapWithinFormatLimits) == 0u || (dstCapabilities & Texture::s_TransferCapWithinFormatLimits) == 0u){
        rejectCommandRecording(s_OperationName, FOUNDATION_TEXT("native image formats do not support the requested shapes"));
        return;
    }

    VkImageCopy region{};
    region.srcSubresource = VulkanDetail::BuildImageSubresourceLayers(contract->aspectMask, contract->sourceSlice.mipLevel, contract->sourceSlice.arraySlice);
    region.srcOffset = { static_cast<i32>(contract->sourceSlice.x), static_cast<i32>(contract->sourceSlice.y), static_cast<i32>(contract->sourceSlice.z), };
    region.dstSubresource = VulkanDetail::BuildImageSubresourceLayers(contract->aspectMask, contract->destinationSlice.mipLevel, contract->destinationSlice.arraySlice);
    region.dstOffset = { static_cast<i32>(contract->destinationSlice.x), static_cast<i32>(contract->destinationSlice.y), static_cast<i32>(contract->destinationSlice.z), };
    region.extent = { contract->destinationSlice.width, contract->destinationSlice.height, contract->destinationSlice.depth, };

    switch(contract->queueRequirement){
    case TextureQueueRequirement::Graphics:
        if(!recordAndValidateCommandCapability(GpuQueueCapability::Graphics, s_OperationName))
            return;
        break;
    case TextureQueueRequirement::ComputeOrGraphics:
        if(!recordAndValidateAnyCommandCapability(GpuQueueCapability::Compute | GpuQueueCapability::Graphics, s_OperationName))
            return;
        break;
    default:
        if(!recordAndValidateCommandCapability(GpuQueueCapability::Transfer, s_OperationName))
            return;
        break;
    }

    endActiveRenderPass();
    if(m_commandRecordingFailed)
        return;
    setTextureState(&src, TextureSubresourceSet(contract->sourceSlice.mipLevel, 1u, contract->sourceSlice.arraySlice, 1u), ResourceStates::CopySource);
    if(m_commandRecordingFailed)
        return;
    setCopyDestTextureState(dest, TextureSubresourceSet(contract->destinationSlice.mipLevel, 1u, contract->destinationSlice.arraySlice, 1u));
    if(m_commandRecordingFailed)
        return;

    m_context.deviceDispatch.vkCmdCopyImage(m_currentCmdBuf->m_cmdBuf, src.m_image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, dest.m_image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);

    retainResource(&src);
    retainResource(&dest);
}

b8 CommandList::tryWriteTexture(Texture& dest, u32 arraySlice, u32 mipLevel, const void* data, usize rowPitch, usize depthPitch, TextureUploadAspect::Enum aspect){
    constexpr TStringView s_OperationName = FOUNDATION_TEXT("write texture");
    if(!data){
        rejectCommandRecording(s_OperationName, FOUNDATION_TEXT("source data is null"));
        return false;
    }

    const auto plan = prepareTextureUpload(dest, arraySlice, mipLevel, rowPitch, depthPitch, aspect, s_OperationName);
    if(!plan)
        return false;
    const auto staging = prepareUploadStaging(data, plan->requiredBytes, FOUNDATION_TEXT("writeTexture"), plan->alignment);
    if(!staging){
        rejectCommandRecording(s_OperationName, s_StagingAllocationFailedReason);
        return false;
    }
    if(!__hidden_texture_transfer::IsValidTextureUploadRange(*plan, staging->buffer->m_creationDesc, staging->offset)){
        rejectCommandRecording(s_OperationName, FOUNDATION_TEXT("staging allocation returned an invalid offset or range"));
        return false;
    }
    return recordBufferImageUploadCopy(dest, *staging->buffer, staging->offset, plan->region);
}

b8 CommandList::canCopyBufferToTextureDirect(const Texture& dest, const u32 arraySlice, const u32 mipLevel, const GpuUploadStagingSlice& slice, const usize rowPitch, const usize depthPitch, const TextureUploadAspect::Enum aspect)const noexcept{
    const auto plan = __hidden_texture_transfer::ResolveTextureUploadPlan(dest.m_creationDesc, arraySlice, mipLevel, rowPitch, depthPitch, aspect);
    return plan && canUseTextureUploadSlice(slice, *plan);
}

b8 CommandList::tryCopyBufferToTexture(Texture& dest, u32 arraySlice, u32 mipLevel, const GpuUploadStagingSlice& slice, usize rowPitch, usize depthPitch, TextureUploadAspect::Enum aspect){
    constexpr TStringView s_OperationName = FOUNDATION_TEXT("copy buffer to texture");
    const auto plan = prepareTextureUpload(dest, arraySlice, mipLevel, rowPitch, depthPitch, aspect, s_OperationName);
    if(!plan)
        return false;
    if(!canUseTextureUploadSlice(slice, *plan) || !retainGraphUploadStagingLease(*slice.lease)){
        rejectCommandRecording(s_OperationName, s_StagingAllocationFailedReason);
        return false;
    }
    return recordBufferImageUploadCopy(dest, *slice.buffer, slice.offsetBytes, plan->region);
}

void CommandList::resolveTexture(Texture& dest, Texture& src, const TextureSubresourceSet& dstSubresources, const TextureSubresourceSet& srcSubresources){
    constexpr TStringView s_OperationName = FOUNDATION_TEXT("resolve texture");
    if(!recordAndValidateCommandCapability(GpuQueueCapability::Graphics, s_OperationName))
        return;
    if(!validateTextureTransferResources(dest, src, ResourceStates::ResolveDest, ResourceStates::ResolveSource, s_OperationName))
        return;
    FOUNDATION_ASSERT(
        VulkanTextureDetail::TextureShapePolicy::IsValid(src.m_creationDesc)
        && VulkanTextureDetail::TextureShapePolicy::IsValid(dest.m_creationDesc)
        && VulkanTextureDetail::TextureImagePolicy::IsTextureImageInfoConsistent(src.m_creationDesc, src.m_imageInfo)
        && VulkanTextureDetail::TextureImagePolicy::IsTextureImageInfoConsistent(dest.m_creationDesc, dest.m_imageInfo)
    );
    if(src.m_imageInfo.imageType != dest.m_imageInfo.imageType){
        rejectCommandRecording(s_OperationName, FOUNDATION_TEXT("source and destination image types must match"));
        return;
    }
    if(src.m_creationDesc.sampleCount <= 1u || dest.m_creationDesc.sampleCount != 1u){
        rejectCommandRecording(s_OperationName, FOUNDATION_TEXT("source must be multisampled and destination must be single-sampled"));
        return;
    }
    if(src.m_creationDesc.format != dest.m_creationDesc.format){
        rejectCommandRecording(s_OperationName, FOUNDATION_TEXT("source and destination native formats must match exactly"));
        return;
    }
    FOUNDATION_ASSERT(src.m_imageInfo.format == dest.m_imageInfo.format);
    FOUNDATION_ASSERT(VulkanTextureDetail::TextureImagePolicy::TextureFormatMetadataMatches(src.m_creationDesc.format, src.m_aspectMask, src.m_formatLayout) && VulkanTextureDetail::TextureImagePolicy::TextureFormatMetadataMatches(dest.m_creationDesc.format, dest.m_aspectMask, dest.m_formatLayout));

    if(src.m_aspectMask != VK_IMAGE_ASPECT_COLOR_BIT){
        rejectCommandRecording(s_OperationName, FOUNDATION_TEXT("resolve requires a color format"));
        return;
    }
    FOUNDATION_ASSERT((dest.m_imageInfo.usage & VK_IMAGE_USAGE_TRANSFER_DST_BIT) != 0u && (src.m_imageInfo.usage & VK_IMAGE_USAGE_TRANSFER_SRC_BIT) != 0u);

    const TextureSubresourceSet resolvedSrc = srcSubresources.resolve(src.m_creationDesc, TextureSubresourceMipResolve::Range);
    const TextureSubresourceSet resolvedDst = dstSubresources.resolve(dest.m_creationDesc, TextureSubresourceMipResolve::Range);
    if(!VulkanDetail::IsTextureSubresourceRangeValid(resolvedSrc) || !VulkanDetail::IsTextureSubresourceRangeValid(resolvedDst)){
        rejectCommandRecording(s_OperationName, FOUNDATION_TEXT("source and destination subresource ranges must resolve inside their textures"));
        return;
    }
    if(resolvedSrc.numMipLevels != resolvedDst.numMipLevels || resolvedSrc.numArraySlices != resolvedDst.numArraySlices || !__hidden_texture_transfer::ResolveMipExtentsMatch(dest.m_creationDesc, resolvedDst, src.m_creationDesc, resolvedSrc)){
        rejectCommandRecording(s_OperationName, FOUNDATION_TEXT("source and destination subresource counts and mip extents must match"));
        return;
    }

    const u8 srcCapabilities = src.queryTransferCapabilities();
    if((srcCapabilities & Texture::s_TransferCapOptimalResolve) == 0u){
        rejectCommandRecording(s_OperationName, FOUNDATION_TEXT("native format lacks optimal-tiling transfer or color-attachment support"));
        return;
    }

    const u8 dstCapabilities = dest.queryTransferCapabilities();
    if((srcCapabilities & Texture::s_TransferCapWithinFormatLimits) == 0u || (dstCapabilities & Texture::s_TransferCapWithinFormatLimits) == 0u){
        rejectCommandRecording(s_OperationName, FOUNDATION_TEXT("native image formats do not support the requested shapes and sample counts"));
        return;
    }

    Alloc::ScratchArena scratchArena(VulkanArenaScope::s_TextureResolveArena);
    Vector<VkImageResolve, Alloc::ScratchArena> regions(resolvedSrc.numMipLevels, scratchArena);

    for(MipLevel mipOffset = 0; mipOffset < resolvedSrc.numMipLevels; ++mipOffset){
        const MipLevel srcMipLevel = resolvedSrc.baseMipLevel + mipOffset;
        const MipLevel dstMipLevel = resolvedDst.baseMipLevel + mipOffset;
        const VkExtent3D srcExtent = VulkanDetail::GetTextureMipExtent(src.m_creationDesc, srcMipLevel);

        VkImageResolve region{};
        region.srcSubresource = VulkanDetail::BuildImageSubresourceLayers(VK_IMAGE_ASPECT_COLOR_BIT, srcMipLevel, resolvedSrc.baseArraySlice, resolvedSrc.numArraySlices);
        region.srcOffset = { 0, 0, 0 };
        region.dstSubresource = VulkanDetail::BuildImageSubresourceLayers(VK_IMAGE_ASPECT_COLOR_BIT, dstMipLevel, resolvedDst.baseArraySlice, resolvedDst.numArraySlices);
        region.dstOffset = { 0, 0, 0 };
        region.extent = srcExtent;
        regions[mipOffset] = region;
    }

    endActiveRenderPass();
    if(m_commandRecordingFailed)
        return;
    setTextureState(&src, resolvedSrc, ResourceStates::ResolveSource);
    if(m_commandRecordingFailed)
        return;
    setTextureState(&dest, resolvedDst, ResourceStates::ResolveDest);
    if(m_commandRecordingFailed)
        return;

    m_context.deviceDispatch.vkCmdResolveImage(m_currentCmdBuf->m_cmdBuf, src.m_image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, dest.m_image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, static_cast<u32>(regions.size()), regions.data());

    retainResource(&src);
    retainResource(&dest);
}

b8 CommandList::validateTextureTransferResources(Texture& dest, Texture& src, const ResourceStates::Mask destState, const ResourceStates::Mask srcState, const TStringView operationName){
    if(&src.m_context != &m_context || &dest.m_context != &m_context){
        rejectCommandRecording(operationName, __hidden_texture_transfer::s_TexturesNotOwnedReason);
        return false;
    }
    if(src.m_image == VK_NULL_HANDLE || dest.m_image == VK_NULL_HANDLE){
        rejectCommandRecording(operationName, __hidden_texture_transfer::s_NativeImageNullReason);
        return false;
    }
    if(&src == &dest || src.m_image == dest.m_image){
        rejectCommandRecording(operationName, __hidden_texture_transfer::s_NativeImageNotDistinctReason);
        return false;
    }
    if(!validateTextureForGpuState(&src, srcState, operationName, VK_IMAGE_USAGE_TRANSFER_SRC_BIT))
        return false;
    if(!validateTextureForGpuState(&dest, destState, operationName, VK_IMAGE_USAGE_TRANSFER_DST_BIT))
        return false;
    return true;
}

Expected<VulkanDetail::TextureUploadPlan> CommandList::prepareTextureUpload(Texture& dest, const u32 arraySlice, const u32 mipLevel, const usize rowPitch, const usize depthPitch, const TextureUploadAspect::Enum aspect, const TStringView operationName){
    const TextureDesc& desc = dest.m_creationDesc;
    const auto plan = __hidden_texture_transfer::ResolveTextureUploadPlan(desc, arraySlice, mipLevel, rowPitch, depthPitch, aspect);
    if(!plan){
        rejectCommandRecording(operationName, plan.error());
        return MakeUnexpected(Failure{});
    }
    if(!validateTextureForGpuState(&dest, ResourceStates::CopyDest, operationName, VK_IMAGE_USAGE_TRANSFER_DST_BIT))
        return MakeUnexpected(Failure{});

    const VkImageAspectFlags aspectMask = plan->region.imageSubresource.aspectMask;
    FOUNDATION_ASSERT(VulkanTextureDetail::TextureImagePolicy::IsTextureImageInfoConsistent(desc, dest.m_imageInfo));
    FOUNDATION_ASSERT(VulkanTextureDetail::TextureImagePolicy::TextureFormatMetadataMatches(desc.format, dest.m_aspectMask, dest.m_formatLayout));
    FOUNDATION_ASSERT((dest.m_imageInfo.usage & VK_IMAGE_USAGE_TRANSFER_DST_BIT) != 0u);
    FOUNDATION_ASSERT(VulkanDetail::IsBufferImageCopyAspectMaskSupported(aspectMask));

    const GpuQueueCapability::Mask requiredCapabilities = aspectMask == VK_IMAGE_ASPECT_COLOR_BIT ? GpuQueueCapability::Transfer : GpuQueueCapability::Graphics;
    if(!recordAndValidateCommandCapability(requiredCapabilities, operationName))
        return MakeUnexpected(Failure{});
    return *plan;
}

b8 CommandList::canUseTextureUploadSlice(const GpuUploadStagingSlice& slice, const VulkanDetail::TextureUploadPlan& plan)const noexcept{
    const u64 optimalAlign = Max<u64>(1u, m_context.physicalDeviceProperties.limits.optimalBufferCopyOffsetAlignment);
    return
        slice.valid()
        && slice.deviceGeneration == m_context.deviceGeneration
        && &slice.buffer->m_context == &m_context
        && slice.lease->m_buffer.get() == slice.buffer
        && plan.requiredBytes <= slice.sizeBytes
        && __hidden_texture_transfer::IsValidTextureUploadRange(plan, slice.buffer->m_creationDesc, slice.offsetBytes)
        && (slice.offsetBytes % optimalAlign) == 0u
        && isBufferReadyForCommandQueue(slice.buffer, VK_BUFFER_USAGE_TRANSFER_SRC_BIT)
    ;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 CommandList::recordBufferImageUploadCopy(Texture& dest, Buffer& stagingBuffer, const u64 stagingOffset, VkBufferImageCopy region){
    endActiveRenderPass();
    if(m_commandRecordingFailed)
        return false;
    setCopyDestTextureState(dest, TextureSubresourceSet(region.imageSubresource.mipLevel, 1u, region.imageSubresource.baseArrayLayer, 1u));
    if(m_commandRecordingFailed)
        return false;

    region.bufferOffset = stagingOffset;
    m_context.deviceDispatch.vkCmdCopyBufferToImage(m_currentCmdBuf->m_cmdBuf, stagingBuffer.m_buffer, dest.m_image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);

    retainResource(&dest);
    retainStagingBuffer(stagingBuffer);
    return !m_commandRecordingFailed;
}


NWB_VULKAN_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

