// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <core/graphics/vulkan/texture/texture_image_policy.h>
#include <core/graphics/vulkan/backend.h>
#include <core/graphics/vulkan/buffer/buffer_resource_detail.h>
#include <core/graphics/vulkan/texture/texture_resource_detail.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


inline constexpr u32 s_InvalidQueueOwnershipDomain = Limit<u32>::s_Max;


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] inline u32 GetQueueOwnershipDomain(const Device& device, const GpuPhysicalQueueId& queue)noexcept{ return device.getQueueFamilyIndex(queue); }

using VulkanBufferDetail::IsBufferResourceStateMaskValid;
using VulkanTextureDetail::IsTextureResourceStateMaskValid;
using VulkanBufferDetail::IsBufferDescriptionCompatibleWithResourceStates;
using VulkanDetail::IsBufferRangeInBounds;

[[nodiscard]] constexpr b8 AreTextureReadStatesCompatible(const ResourceStates::Mask lhs, const ResourceStates::Mask rhs)noexcept{
    constexpr ResourceStates::Mask s_ReadStates = ResourceStates::ShaderResource | ResourceStates::DepthRead;
    return lhs != ResourceStates::Unknown && rhs != ResourceStates::Unknown && ((lhs | rhs) & ~s_ReadStates) == ResourceStates::Unknown;
}

[[nodiscard]] constexpr b8 AreBufferReadStatesCompatible(const ResourceStates::Mask lhs, const ResourceStates::Mask rhs)noexcept{
    constexpr ResourceStates::Mask s_ReadStates =
        ResourceStates::ConstantBuffer
        | ResourceStates::VertexBuffer
        | ResourceStates::IndexBuffer
        | ResourceStates::IndirectArgument
        | ResourceStates::ShaderResource;
    return lhs != ResourceStates::Unknown && rhs != ResourceStates::Unknown && ((lhs | rhs) & ~s_ReadStates) == ResourceStates::Unknown;
}

[[nodiscard]] inline b8 IsBufferReadyForState(const Device& device, const ResourceStates::Mask state, Buffer* buffer)noexcept{
    return device.isBufferReadyForGpuUse(buffer, buffer ? VulkanBufferDetail::RequiredBufferUsageForResourceStates(buffer->getCreationDescription(), state) : 0u);
}

[[nodiscard]] inline b8 IsTextureReadyForState(const Device& device, const ResourceStates::Mask state, Texture* texture)noexcept{ return device.isTextureReadyForGpuUse(texture, VulkanTextureDetail::TextureImagePolicy::RequiredImageUsageForResourceStates(state)); }


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

