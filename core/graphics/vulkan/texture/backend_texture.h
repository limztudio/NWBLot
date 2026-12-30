// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <core/graphics/vulkan/context/backend_core_context.h>
#include <core/graphics/vulkan/context/backend_resource_context.h>
#include <core/graphics/vulkan/memory/heap_binding_contract.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct TextureViewKey{
    TextureSubresourceSet subresources;
    TextureDimension::Enum dimension = TextureDimension::Unknown;
    Format::Enum format = Format::UNKNOWN;
    b8 depthOnlyAspect = false;
};

inline b8 operator==(const TextureViewKey& lhs, const TextureViewKey& rhs)noexcept{
    return lhs.subresources == rhs.subresources && lhs.dimension == rhs.dimension && lhs.format == rhs.format && lhs.depthOnlyAspect == rhs.depthOnlyAspect;
}

struct TextureViewKeyHasher{
    usize operator()(const TextureViewKey& value)const noexcept{
        usize seed = 0;
        ::HashCombine(seed, value.subresources);
        ::HashCombine(seed, static_cast<u32>(value.dimension));
        ::HashCombine(seed, static_cast<u32>(value.format));
        ::HashCombine(seed, static_cast<u32>(value.depthOnlyAspect));
        return seed;
    }
};


class Texture final : public RefCounter<GraphicsResource>{
    friend Expected<VkImageViewCreateInfo> VulkanDetail::BuildTextureImageViewCreateInfo(
        Texture& texture,
        const TextureSubresourceSet& resolvedSubresources,
        TextureDimension::Enum dimension,
        Format::Enum format,
        TStringView operationName,
        b8 assertFailure,
        b8 depthOnlyAspect
    );

    friend class BackendContext;
    friend class Device;
    friend class CommandList;
    friend class CommandBufferResourceReferences;
    friend class Framebuffer;
    friend class FramebufferRenderingPreparation;
    friend class DescriptorBufferManager;
    friend class GpuDescriptorHeap;
    friend class StateTracker;
    friend class VulkanAllocator;
    friend class Queue;
    friend class TrackedCommandBuffer;


private:
    static constexpr u8 s_TransferCapInitialized = 1u << 0u;
    static constexpr u8 s_TransferCapOptimalTransfer = 1u << 1u;
    static constexpr u8 s_TransferCapOptimalResolve = 1u << 2u;
    static constexpr u8 s_TransferCapWithinFormatLimits = 1u << 3u;


public:
    Texture(const VulkanContext& context, const TextureDesc& creationDesc, const VkImageCreateInfo& imageInfo, b8 initialStateKnown, VulkanAllocator& allocator);
    virtual ~Texture()noexcept override;


public:
    [[nodiscard]] const TextureDesc& getDescription()const noexcept{ return m_desc; }

    [[nodiscard]] const TextureDesc& getCreationDescription()const noexcept{ return m_creationDesc; }
    [[nodiscard]] b8 descriptionMatchesCreation()const noexcept;
    [[nodiscard]] u16 getDeviceGeneration()const noexcept{ return m_context.deviceGeneration; }
    [[nodiscard]] u64 getResourceInstanceId()const noexcept{ return m_resourceInstanceId; }
    [[nodiscard]] ResourceQueueAdmissionSnapshot getQueueAdmissionSnapshot()const noexcept{
        return ResourceQueueAdmissionSnapshot{
            .queueFamilyIndices = m_imageQueueFamilyIndices.empty() ? nullptr : m_imageQueueFamilyIndices.data(),
            .queueFamilyIndexCount = static_cast<u32>(m_imageQueueFamilyIndices.size()),
            .admittedQueueClasses = m_creationDesc.queueSharing,
            .usesConcurrentSharing = m_imageInfo.sharingMode == VK_SHARING_MODE_CONCURRENT,
        };
    }
    [[nodiscard]] ResourceStates::Mask resolveTaskGraphImportInitialState()const noexcept;
    [[nodiscard]] virtual Object getNativeHandle(ObjectType objectType)noexcept override;
    [[nodiscard]] Expected<Object> getNativeView(ObjectType objectType, Format::Enum format, TextureSubresourceSet subresources, TextureDimension::Enum dimension, b8);

    [[nodiscard]] Expected<VkImageView> getView(const TextureSubresourceSet& subresources, TextureDimension::Enum dimension, Format::Enum format, b8 depthOnlyAspect = false);


private:
    [[nodiscard]] u8 queryTransferCapabilities()const noexcept;
    [[nodiscard]] b8 canRevokeUnmanagedNativeImage(VkImage expectedNativeImage)noexcept;
    [[nodiscard]] b8 prepareRevokeUnmanagedNativeImage(VkImage expectedNativeImage)noexcept;
    void commitRevokeUnmanagedNativeImage(VkImage expectedNativeImage)noexcept;
    void releasePreparedRevokeUnmanagedNativeImageIdentity(VkImage expectedNativeImage)noexcept;
    [[nodiscard]] b8 isRetainedSubresourceStateKnown(ArraySlice arraySlice, MipLevel mipLevel)noexcept;
    void setRetainedSubresourceStateKnown(ArraySlice arraySlice, MipLevel mipLevel, b8 known)noexcept;


private:
    TextureDesc m_desc;
    const TextureDesc m_creationDesc;
    VulkanDetail::TextureFormatBlockLayout m_formatLayout;
    VkImageAspectFlags m_aspectMask = 0;

    VkImage m_image = VK_NULL_HANDLE;
    VkImage m_preparedRevokedNativeImage = VK_NULL_HANDLE;
    VulkanAllocationHandle m_allocation = nullptr;
    const Vector<u32, Alloc::GlobalArena> m_imageQueueFamilyIndices;
    const VkImageCreateInfo m_imageInfo{};
    HeapHandle m_boundHeap;
    VulkanDetail::HeapBindingRange m_heapBindingRange;
    Futex m_memoryBindingMutex;
    Atomic<b8> m_nativeIdentityRegistered{ false };
    Atomic<b8> m_gpuReady{ false };
    mutable Atomic<u8> m_transferCapabilityCache{ 0u };

    Futex m_viewsMutex;
    HashMap<TextureViewKey, VkImageView, Alloc::GlobalArena, TextureViewKeyHasher, EqualTo<TextureViewKey>> m_views;
    Atomic<u64> m_retainedSubresourceInlineMask{ 0u };
    mutable Vector<u64, Alloc::GlobalArena> m_retainedSubresourceOverflowWords;

    const b8 m_creationInitialStateKnown;
    b8 m_managed = true;
    const u64 m_resourceInstanceId;
    const VulkanContext& m_context;
    VulkanAllocator& m_allocator;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

