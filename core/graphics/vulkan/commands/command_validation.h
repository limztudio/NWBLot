// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <core/graphics/vulkan/module.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace VulkanDetail{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] constexpr VkPrimitiveTopology GetPrimitiveTopology(const PrimitiveType::Enum primitiveType)noexcept{
    switch(primitiveType){
    case PrimitiveType::PointList: return VK_PRIMITIVE_TOPOLOGY_POINT_LIST;
    case PrimitiveType::LineList: return VK_PRIMITIVE_TOPOLOGY_LINE_LIST;
    case PrimitiveType::LineStrip: return VK_PRIMITIVE_TOPOLOGY_LINE_STRIP;
    case PrimitiveType::TriangleList: return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    case PrimitiveType::TriangleStrip: return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
    case PrimitiveType::TriangleFan: return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_FAN;
    case PrimitiveType::TriangleListWithAdjacency: return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST_WITH_ADJACENCY;
    case PrimitiveType::TriangleStripWithAdjacency: return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP_WITH_ADJACENCY;
    case PrimitiveType::PatchList: return VK_PRIMITIVE_TOPOLOGY_PATCH_LIST;
    default: return VK_PRIMITIVE_TOPOLOGY_MAX_ENUM;
    }
}

[[nodiscard]] constexpr b8 TextureSubresourceRangesOverlap(const TextureSubresourceSet& lhs, const TextureSubresourceSet& rhs)noexcept{
    const u64 lhsMipEnd = static_cast<u64>(lhs.baseMipLevel) + lhs.numMipLevels;
    const u64 rhsMipEnd = static_cast<u64>(rhs.baseMipLevel) + rhs.numMipLevels;
    const u64 lhsArrayEnd = static_cast<u64>(lhs.baseArraySlice) + lhs.numArraySlices;
    const u64 rhsArrayEnd = static_cast<u64>(rhs.baseArraySlice) + rhs.numArraySlices;
    return lhs.baseMipLevel < rhsMipEnd && rhs.baseMipLevel < lhsMipEnd && lhs.baseArraySlice < rhsArrayEnd && rhs.baseArraySlice < lhsArrayEnd;
}

[[nodiscard]] constexpr TextureDimension::Enum GetFramebufferAttachmentViewDimension(const TextureDesc& desc, const TextureSubresourceSet& resolvedSubresources)noexcept{
    const b8 arrayView = resolvedSubresources.numArraySlices > 1u;
    switch(desc.dimension){
    case TextureDimension::Texture2D:
    case TextureDimension::Texture2DArray:
    case TextureDimension::TextureCube:
    case TextureDimension::TextureCubeArray:
        return arrayView ? TextureDimension::Texture2DArray : TextureDimension::Texture2D;
    case TextureDimension::Texture2DMS:
    case TextureDimension::Texture2DMSArray:
        return arrayView ? TextureDimension::Texture2DMSArray : TextureDimension::Texture2DMS;
    case TextureDimension::Texture3D:
        return arrayView ? TextureDimension::Unknown : TextureDimension::Texture2D;
    default:
        return TextureDimension::Unknown;
    }
}

[[nodiscard]] constexpr b8 IsFramebufferAttachmentSubresourceSetValid(const TextureDesc& desc, const TextureSubresourceSet& subresources)noexcept{
    if(desc.mipLevels == 0u || subresources.baseMipLevel >= desc.mipLevels)
        return false;
    const u32 remainingMipLevels = desc.mipLevels - subresources.baseMipLevel;
    if(subresources.numMipLevels == TextureSubresourceSet::s_AllMipLevels){
        if(remainingMipLevels != 1u)
            return false;
    }
    else if(subresources.numMipLevels != 1u)
        return false;

    switch(desc.dimension){
    case TextureDimension::Texture1DArray:
    case TextureDimension::Texture2DArray:
    case TextureDimension::TextureCube:
    case TextureDimension::TextureCubeArray:
    case TextureDimension::Texture2DMSArray:
        if(subresources.baseArraySlice >= desc.arraySize)
            return false;
        if(subresources.numArraySlices == TextureSubresourceSet::s_AllArraySlices)
            return true;
        return subresources.numArraySlices != 0u && subresources.numArraySlices <= desc.arraySize - subresources.baseArraySlice;
    default:
        return subresources.baseArraySlice == 0u && (subresources.numArraySlices == 1u || subresources.numArraySlices == TextureSubresourceSet::s_AllArraySlices);
    }
}

struct RenderPassAttachmentOperations{
    VkAttachmentLoadOp loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    VkAttachmentStoreOp storeOp = VK_ATTACHMENT_STORE_OP_STORE;
};

[[nodiscard]] constexpr b8 IsRenderPassAttachmentActionsValid(const RenderPassAttachmentActions& actions)noexcept{
    return actions.loadAction < RenderPassLoadAction::kCount && actions.storeAction < RenderPassStoreAction::kCount;
}

[[nodiscard]] constexpr VkAttachmentLoadOp ConvertRenderPassLoadAction(const RenderPassLoadAction::Enum action)noexcept{
    switch(action){
    case RenderPassLoadAction::Load:
        return VK_ATTACHMENT_LOAD_OP_LOAD;
    case RenderPassLoadAction::Clear:
        return VK_ATTACHMENT_LOAD_OP_CLEAR;
    case RenderPassLoadAction::Discard:
        return VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    default:
        return VK_ATTACHMENT_LOAD_OP_MAX_ENUM;
    }
}

[[nodiscard]] constexpr VkAttachmentStoreOp ConvertRenderPassStoreAction(const RenderPassStoreAction::Enum action)noexcept{
    switch(action){
    case RenderPassStoreAction::Store:
        return VK_ATTACHMENT_STORE_OP_STORE;
    case RenderPassStoreAction::Discard:
        return VK_ATTACHMENT_STORE_OP_DONT_CARE;
    case RenderPassStoreAction::None:
        return VK_ATTACHMENT_STORE_OP_NONE;
    default:
        return VK_ATTACHMENT_STORE_OP_MAX_ENUM;
    }
}

[[nodiscard]] constexpr b8 PreservesReadOnlyAttachment(const RenderPassAttachmentActions& actions)noexcept{
    return actions.loadAction == RenderPassLoadAction::Load && actions.storeAction != RenderPassStoreAction::Discard;
}

[[nodiscard]] constexpr RenderPassAttachmentOperations ConvertRenderPassAttachmentActions(const RenderPassAttachmentActions& actions, const b8 readOnly)noexcept{
    if(readOnly)
        return { VK_ATTACHMENT_LOAD_OP_LOAD, VK_ATTACHMENT_STORE_OP_NONE };
    return { ConvertRenderPassLoadAction(actions.loadAction), ConvertRenderPassStoreAction(actions.storeAction) };
}

[[nodiscard]] b8 IsPipelineColorAttachmentFormatClassValid(Format::Enum format)noexcept;

[[nodiscard]] constexpr b8 IsStridedBufferRangeValid(const BufferDesc& desc, const u64 bindingOffsetBytes, const u32 firstElement, const u32 elementCount, const u32 elementStrideBytes, const u32 requiredElementBytes)noexcept{
    if(elementCount == 0u)
        return true;
    if(elementStrideBytes == 0u || requiredElementBytes == 0u || requiredElementBytes > elementStrideBytes)
        return false;
    const u64 firstElementOffsetBytes = static_cast<u64>(firstElement) * elementStrideBytes;
    if(bindingOffsetBytes > Limit<u64>::s_Max - firstElementOffsetBytes)
        return false;
    const u64 firstRequiredByte = bindingOffsetBytes + firstElementOffsetBytes;
    const u64 remainingElementCount = static_cast<u64>(elementCount) - 1u;
    const u64 remainingElementBytes = remainingElementCount * elementStrideBytes;
    if(firstRequiredByte > Limit<u64>::s_Max - remainingElementBytes)
        return false;
    const u64 lastElementOffsetBytes = firstRequiredByte + remainingElementBytes;
    return lastElementOffsetBytes <= desc.byteSize && requiredElementBytes <= desc.byteSize - lastElementOffsetBytes;
}

[[nodiscard]] constexpr u32 GetIndexElementByteSize(const Format::Enum format)noexcept{
    return format == Format::R16_UINT ? sizeof(u16) : format == Format::R32_UINT ? sizeof(u32) : 0u;
}

[[nodiscard]] constexpr b8 IsIndexFormatSupported(const Format::Enum format, const b8 fullDrawIndexUint32Enabled)noexcept{
    return format == Format::R16_UINT || (format == Format::R32_UINT && fullDrawIndexUint32Enabled);
}

[[nodiscard]] constexpr b8 IsStencilReadOnlyCompatible(const DepthStencilState& state)noexcept{
    const auto keepsStencil = [](const DepthStencilState::StencilOpDesc& stencilState)constexpr noexcept{
        return stencilState.failOp == StencilOp::Keep && stencilState.depthFailOp == StencilOp::Keep && stencilState.passOp == StencilOp::Keep;
    };
    return !state.stencilEnable || state.stencilWriteMask == 0u || (keepsStencil(state.frontFaceStencil) && keepsStencil(state.backFaceStencil));
}

[[nodiscard]] constexpr b8 IsDepthStencilReadOnlyCompatible(const DepthStencilState& state, const VkImageAspectFlags attachmentAspects)noexcept{
    const b8 depthCompatible = (attachmentAspects & VK_IMAGE_ASPECT_DEPTH_BIT) == 0u || !state.depthTestEnable || !state.depthWriteEnable;
    const b8 stencilCompatible = (attachmentAspects & VK_IMAGE_ASPECT_STENCIL_BIT) == 0u || IsStencilReadOnlyCompatible(state);
    return depthCompatible && stencilCompatible;
}

[[nodiscard]] constexpr b8 IsIndexDrawRangeValid(const BufferDesc& desc, const u64 bindingOffsetBytes, const u32 startIndex, const u32 indexCount, const u32 indexElementByteSize)noexcept{
    if(indexElementByteSize == 0u || (bindingOffsetBytes % indexElementByteSize) != 0u)
        return false;

    const u64 startOffsetBytes = static_cast<u64>(startIndex) * indexElementByteSize;
    const u64 indexBytes = static_cast<u64>(indexCount) * indexElementByteSize;
    if(bindingOffsetBytes > Limit<u64>::s_Max - startOffsetBytes)
        return false;
    const u64 drawOffsetBytes = bindingOffsetBytes + startOffsetBytes;
    return drawOffsetBytes <= desc.byteSize && indexBytes <= desc.byteSize - drawOffsetBytes;
}

[[nodiscard]] constexpr b8 IsIndirectCommandRangeValid(const BufferDesc& desc, const u64 offsetBytes, const u64 commandSizeBytes, const u32 commandCount)noexcept{
    if(commandCount == 0u || commandSizeBytes == 0u || (offsetBytes & s_BufferAlignmentMask) != 0u)
        return false;
    if(commandSizeBytes > Limit<u64>::s_Max / commandCount)
        return false;
    const u64 totalBytes = commandSizeBytes * commandCount;
    return offsetBytes <= desc.byteSize && totalBytes <= desc.byteSize - offsetBytes;
}

[[nodiscard]] constexpr b8 IsIndirectDrawCountValid(const u32 drawCount, const u32 maximumDrawCount, const b8 multiDrawIndirectEnabled)noexcept{
    return drawCount != 0u && drawCount <= maximumDrawCount && (drawCount == 1u || multiDrawIndirectEnabled);
}

[[nodiscard]] constexpr b8 AreMeshDispatchGroupCountsValid(const u32 groupsX, const u32 groupsY, const u32 groupsZ, const Array<u32, 3>& maximumGroupCounts, const u32 maximumTotalGroupCount)noexcept{
    if(groupsX == 0u || groupsY == 0u || groupsZ == 0u || groupsX > maximumGroupCounts[0u] || groupsY > maximumGroupCounts[1u] || groupsZ > maximumGroupCounts[2u])
        return false;

    const u64 xy = static_cast<u64>(groupsX) * groupsY;
    return xy <= static_cast<u64>(maximumTotalGroupCount) / groupsZ;
}

struct MeshDispatchLimits{
    Array<u32, 3> maximumGroupCounts = {};
    u32 maximumTotalGroupCount = 0u;
};

[[nodiscard]] MeshDispatchLimits GetMeshDispatchLimits(const VkPhysicalDeviceMeshShaderPropertiesEXT& properties, b8 taskShaderActive)noexcept;

[[nodiscard]] inline b8 ViewportsEqual(const FixedVector<Viewport, s_MaxViewports>& lhs, const FixedVector<Viewport, s_MaxViewports>& rhs)noexcept{
    if(lhs.size() != rhs.size())
        return false;
    const Viewport* const lhsData = lhs.data();
    const Viewport* const rhsData = rhs.data();
    for(usize i = 0u; i < lhs.size(); ++i){
        if(!(lhsData[i] == rhsData[i]))
            return false;
    }
    return true;
}

[[nodiscard]] inline b8 ScissorsEqual(const FixedVector<Rect, s_MaxViewports>& lhs, const FixedVector<Rect, s_MaxViewports>& rhs)noexcept{
    if(lhs.size() != rhs.size())
        return false;
    const Rect* const lhsData = lhs.data();
    const Rect* const rhsData = rhs.data();
    for(usize i = 0u; i < lhs.size(); ++i){
        if(!(lhsData[i] == rhsData[i]))
            return false;
    }
    return true;
}

inline void CopyViewportStateCompact(ViewportState& dst, const ViewportState& src)noexcept{
    dst.viewports.resize(src.viewports.size());
    for(usize i = 0u; i < src.viewports.size(); ++i)
        dst.viewports.data()[i] = src.viewports.data()[i];
    dst.scissorRects.resize(src.scissorRects.size());
    for(usize i = 0u; i < src.scissorRects.size(); ++i)
        dst.scissorRects.data()[i] = src.scissorRects.data()[i];
}

inline void ComputeViewportScissorDiff(
    const ViewportState& previous,
    const ViewportState& next,
    const b8 hasPreviousState,
    b8& outUpdateViewport,
    b8& outUpdateScissor,
    b8& outExplicitScissorsEqual
)noexcept{
    const b8 viewportsEqual = hasPreviousState && ViewportsEqual(previous.viewports, next.viewports);
    outExplicitScissorsEqual = hasPreviousState && ScissorsEqual(previous.scissorRects, next.scissorRects);
    outUpdateViewport = !viewportsEqual;
    outUpdateScissor = !outExplicitScissorsEqual || (next.scissorRects.empty() && !viewportsEqual);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

