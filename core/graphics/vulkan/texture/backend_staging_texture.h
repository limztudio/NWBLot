// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <core/graphics/vulkan/context/backend_core_context.h>
#include <core/graphics/vulkan/context/backend_resource_context.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class StagingTexture final : public RefCounter<GraphicsResource>{
    friend class Device;
    friend class CommandList;
    friend class VulkanAllocator;


public:
    StagingTexture(const VulkanContext& context, VulkanAllocator& allocator)noexcept;
    virtual ~StagingTexture()noexcept override;


public:
    [[nodiscard]] const TextureDesc& getDescription()const noexcept{ return m_desc; }
    [[nodiscard]] u16 getDeviceGeneration()const noexcept{ return m_context.deviceGeneration; }
    [[nodiscard]] CpuAccessMode::Enum getCpuAccess()const noexcept{ return m_cpuAccess; }


private:
    TextureDesc m_desc;
    TextureDesc m_creationDesc;
    VulkanDetail::TextureFormatBlockLayout m_formatLayout;
    VkImageAspectFlags m_aspectMask = 0;
    u64 m_arrayByteSize = 0;
    u64 m_totalByteSize = 0;
    VkSharingMode m_creationSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    Futex m_mappingMutex;
    VulkanDetail::StagingTextureMipLayoutVector m_mipLayouts;
    VulkanDetail::StagingTextureQueueFamilyVector m_admittedQueueFamilies;

    VkBuffer m_buffer = VK_NULL_HANDLE;
    VulkanAllocationHandle m_allocation = nullptr;
    void* m_mappedMemory = nullptr;

    u32 m_bufferOffsetAlignment = 0;
    ResourceQueueSharing::Mask m_creationQueueSharing = ResourceQueueSharing::Exclusive;
    CpuAccessMode::Enum m_cpuAccess{};
    b8 m_requiresInvalidate = false;
    const VulkanContext& m_context;
    VulkanAllocator& m_allocator;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

