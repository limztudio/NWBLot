// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "texture_image_policy.h"
#include "texture_shape_policy.h"
#include <core/graphics/vulkan/backend.h>
#include <core/graphics/vulkan/arena_names.h>
#include "texture_resource_detail.h"
#include <core/graphics/vulkan/memory/native_sharing_validation.h>

#include <core/graphics/rhi/queue_sharing.h>

#include <global/bit.h>
#include <global/simd/vector_arithmetic.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace VulkanTextureDetail{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


Expected<TextureHandle> Device::createTexture(const TextureDesc& d){
    const auto metadata = VulkanTextureDetail::TextureImagePolicy::ValidateTextureCreateDesc(d, FOUNDATION_TEXT("create texture"), true);
    if(!metadata)
        return MakeUnexpected(Failure{});

    VkImageCreateInfo imageInfo = VulkanTextureDetail::TextureImagePolicy::BuildTextureImageCreateInfo(d, *metadata);
    const QueueFamilySharingInfo sharingInfo = ResolveQueueFamilySharing(d.queueSharing, m_context);
    imageInfo.sharingMode = sharingInfo.mode;
    imageInfo.queueFamilyIndexCount = sharingInfo.familyIndexCount;
    imageInfo.pQueueFamilyIndices = sharingInfo.data();

    TextureHandle texture(NewArenaObject<Texture>(m_context.objectArena, m_context, d, imageInfo, false, m_allocator), TextureHandle::deleter_type(&m_context.objectArena), s_AdoptRef);
    if(!texture)
        return MakeUnexpected(Failure{});
    texture->m_formatLayout = metadata->formatLayout;
    texture->m_aspectMask = metadata->aspectMask;

    VkResult res;
    if(d.isVirtual)
        res = m_context.deviceDispatch.vkCreateImage(m_context.device, &imageInfo, m_context.allocationCallbacks, &texture->m_image);
    else
        res = m_allocator.createTexture(*texture, imageInfo);
    if(res != VK_SUCCESS){
        FOUNDATION_ASSERT_MSG(false, FOUNDATION_TEXT("Vulkan: Failed to create image"));
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to create image: {}"), ResultToString(res));
        return MakeUnexpected(Failure{});
    }
    if(!m_allocator.tryRegisterTextureNativeIdentity(*texture)){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to create texture: native image identity is already registered"));
        FOUNDATION_ASSERT_MSG(false, FOUNDATION_TEXT("Vulkan: A newly created texture duplicated a live native image identity"));
        return MakeUnexpected(Failure{});
    }
    if(!d.isVirtual)
        texture->m_gpuReady.store(true, MemoryOrder::release);

    return texture;
}

Expected<MemoryRequirements> Device::getTextureMemoryRequirements(Texture& texture){
    if(&texture.m_context != &m_context || &texture.m_allocator != &m_allocator){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to get texture memory requirements: texture belongs to another device"));
        return MakeUnexpected(Failure{});
    }
    if(!texture.m_managed || !texture.m_creationDesc.isVirtual || texture.m_allocation != nullptr){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to get texture memory requirements: texture is not a managed virtual texture"));
        return MakeUnexpected(Failure{});
    }
    if(texture.m_image == VK_NULL_HANDLE || texture.m_imageInfo.tiling != VK_IMAGE_TILING_OPTIMAL){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to get texture memory requirements: native optimal image is invalid"));
        return MakeUnexpected(Failure{});
    }

    VkImageMemoryRequirementsInfo2 requirementsInfo{};
    requirementsInfo.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_REQUIREMENTS_INFO_2;
    requirementsInfo.image = texture.m_image;
    VkMemoryRequirements2 memoryRequirements{};
    memoryRequirements.sType = VK_STRUCTURE_TYPE_MEMORY_REQUIREMENTS_2;
    m_context.deviceDispatch.vkGetImageMemoryRequirements2(m_context.device, &requirementsInfo, &memoryRequirements);

    MemoryRequirements result;
    result.size = memoryRequirements.memoryRequirements.size;
    result.alignment = memoryRequirements.memoryRequirements.alignment;
    return result;
}

b8 Device::bindTextureMemory(Texture& texture, Heap& heap, u64 offset){
    if(&texture.m_context != &m_context || &texture.m_allocator != &m_allocator){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to bind texture memory: texture belongs to another device"));
        return false;
    }
    if(!texture.m_managed || !texture.m_creationDesc.isVirtual || texture.m_allocation != nullptr){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to bind texture memory: texture is not a managed virtual texture"));
        return false;
    }
    if(texture.m_image == VK_NULL_HANDLE || texture.m_imageInfo.tiling != VK_IMAGE_TILING_OPTIMAL){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to bind texture memory: native optimal image is invalid"));
        return false;
    }

    Heap& memoryHeap = heap;
    if(&memoryHeap.m_context != &m_context || &memoryHeap.m_allocator != &m_allocator){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to bind texture memory: heap belongs to another device"));
        return false;
    }
    if(memoryHeap.m_allocation == nullptr || memoryHeap.m_memory == VK_NULL_HANDLE){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to bind texture memory: heap is invalid"));
        return false;
    }
    HeapHandle retainedHeap(&heap, HeapHandle::deleter_type(&memoryHeap.m_context.objectArena));
    NothrowScopedLock resourceLock(texture.m_memoryBindingMutex);
    if(texture.m_boundHeap){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to bind texture memory: texture memory was already bound"));
        return false;
    }

    VkMemoryDedicatedRequirements dedicatedRequirements{};
    dedicatedRequirements.sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_REQUIREMENTS;
    VkMemoryRequirements2 memoryRequirements{};
    memoryRequirements.sType = VK_STRUCTURE_TYPE_MEMORY_REQUIREMENTS_2;
    memoryRequirements.pNext = &dedicatedRequirements;
    VkImageMemoryRequirementsInfo2 requirementsInfo{};
    requirementsInfo.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_REQUIREMENTS_INFO_2;
    requirementsInfo.image = texture.m_image;
    m_context.deviceDispatch.vkGetImageMemoryRequirements2(m_context.device, &requirementsInfo, &memoryRequirements);

    ScopedLock heapLock(memoryHeap.m_bindingMutex);
    const auto bindingRange = validateHeapMemoryBinding(
        memoryHeap,
        memoryRequirements.memoryRequirements,
        dedicatedRequirements,
        offset,
        VulkanDetail::HeapBindingResourceClass::OptimalImage,
        FOUNDATION_TEXT("bind texture memory"),
        VulkanArenaScope::s_TextureResourceLabel
    );
    if(!bindingRange)
        return false;

    const Heap::BindingReservation reservation{
        .owner = MakeNotNull<const void*>(&texture),
        .range = *bindingRange,
        .resourceClass = VulkanDetail::HeapBindingResourceClass::OptimalImage,
    };
    memoryHeap.m_bindingReservations.push_back(reservation);

    const VkResult res = m_allocator.bindHeapTextureMemory(texture, memoryHeap, offset);
    if(res != VK_SUCCESS){
        memoryHeap.m_bindingReservations.pop_back();
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to bind texture memory: {}"), ResultToString(res));
        return false;
    }
    texture.m_heapBindingRange = *bindingRange;
    texture.m_boundHeap = Move(retainedHeap);

    return true;
}

b8 Device::isTextureReadyForGpuUse(Texture* textureResource, const VkImageUsageFlags requiredUsage)const noexcept{
    if(!textureResource)
        return false;

    Texture& texture = *textureResource;
    if(&texture.m_context != &m_context || &texture.m_allocator != &m_allocator)
        return false;
    FOUNDATION_ASSERT(texture.descriptionMatchesCreation());
    FOUNDATION_ASSERT(VulkanTextureDetail::TextureImagePolicy::IsTextureImageInfoConsistent(texture.m_creationDesc, texture.m_imageInfo));
    if((texture.m_imageInfo.usage & requiredUsage) != requiredUsage)
        return false;
    if(texture.m_managed && !texture.m_creationDesc.isVirtual)
        return texture.m_gpuReady.load(MemoryOrder::acquire);

    NothrowScopedLock resourceLock(texture.m_memoryBindingMutex);
    if(texture.m_image == VK_NULL_HANDLE)
        return false;
    if(!texture.m_nativeIdentityRegistered.load(MemoryOrder::acquire))
        return false;
    if(!texture.m_managed)
        return true;

    if(texture.m_allocation || !texture.m_boundHeap || texture.m_heapBindingRange.size == 0u)
        return false;

    Heap& heap = *texture.m_boundHeap.get();
    NothrowScopedLock heapLock(heap.m_bindingMutex);
    return &heap.m_context == &m_context && &heap.m_allocator == &m_allocator && heap.m_allocation != nullptr && heap.m_memory != VK_NULL_HANDLE;
}

Expected<TextureHandle> Device::createHandleForNativeTexture(const ObjectType objectType, const Object nativeTextureHandle, const TextureDesc& desc, const NativeTextureProvenance& nativeProvenance){
    if(objectType != ObjectTypes::s_Image){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to create texture handle for native texture: object type is not VK_Image"));
        return MakeUnexpected(Failure{});
    }

    auto* nativeImage = static_cast<VkImage>(static_cast<VkImage_T*>(nativeTextureHandle));
    if(nativeImage == VK_NULL_HANDLE){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to create texture handle for native texture: image handle is null"));
        return MakeUnexpected(Failure{});
    }
    const auto metadata = VulkanTextureDetail::TextureImagePolicy::ValidateTextureCreateDesc(desc, FOUNDATION_TEXT("create texture handle for native texture"), false);
    if(!metadata)
        return MakeUnexpected(Failure{});
    if(nativeProvenance.usage == 0u){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to create texture handle for native texture: native usage is zero"));
        return MakeUnexpected(Failure{});
    }
    if(!VulkanNativeSharingDetail::ValidateNativeResourceSharing(*this, m_context.instanceDispatch, m_context.physicalDevice, desc.queueSharing, nativeProvenance, "texture handle for native texture"))
        return MakeUnexpected(Failure{});

    VkImageCreateInfo imageInfo = VulkanTextureDetail::TextureImagePolicy::BuildTextureImageCreateInfo(desc, *metadata);
    imageInfo.usage = nativeProvenance.usage;
    imageInfo.flags = nativeProvenance.flags;
    imageInfo.sharingMode = nativeProvenance.sharingMode;
    imageInfo.queueFamilyIndexCount = nativeProvenance.queueFamilyIndexCount;
    imageInfo.pQueueFamilyIndices = nativeProvenance.queueFamilyIndices;
    if(!VulkanTextureDetail::TextureImagePolicy::IsTextureImageInfoConsistent(desc, imageInfo)){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to create texture handle for native texture: native provenance contradicts the logical description or declared initial state"));
        return MakeUnexpected(Failure{});
    }

    TextureHandle texture(NewArenaObject<Texture>(m_context.objectArena, m_context, desc, imageInfo, nativeProvenance.initialStateKnown, m_allocator), TextureHandle::deleter_type(&m_context.objectArena), s_AdoptRef);
    if(!texture)
        return MakeUnexpected(Failure{});
    texture->m_formatLayout = metadata->formatLayout;
    texture->m_aspectMask = metadata->aspectMask;
    texture->m_image = nativeImage;
    texture->m_managed = false;

    if(!m_allocator.tryRegisterTextureNativeIdentity(*texture)){
        NWB_LOGGER_WARNING(FOUNDATION_TEXT("Vulkan: Failed to create texture handle for native texture: a live wrapper already exists"));
        return MakeUnexpected(Failure{});
    }

    return texture;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

