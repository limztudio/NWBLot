// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include <core/graphics/vulkan/backend.h>

#define VMA_IMPLEMENTATION
#include "vma.h"

#include <core/common/log.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_vulkan_allocator{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


inline VmaAllocationCreateInfo BuildDeviceLocalAllocationInfo()noexcept{
    VmaAllocationCreateInfo allocInfo{};
    allocInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
    allocInfo.requiredFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
    return allocInfo;
}

inline VmaAllocationCreateInfo BuildMappedHostAllocationInfo(const VkMemoryPropertyFlags requiredFlags, const VkMemoryPropertyFlags preferredFlags, const VmaAllocationCreateFlags accessFlags)noexcept{
    VmaAllocationCreateInfo allocInfo{};
    allocInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_HOST;
    allocInfo.requiredFlags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | requiredFlags;
    allocInfo.preferredFlags = preferredFlags;
    allocInfo.flags = VMA_ALLOCATION_CREATE_MAPPED_BIT | accessFlags;
    return allocInfo;
}

inline VmaAllocationCreateInfo BuildCpuAccessAllocationInfo(const CpuAccessMode::Enum cpuAccess)noexcept{
    if(cpuAccess == CpuAccessMode::Read){
        return BuildMappedHostAllocationInfo(0, VK_MEMORY_PROPERTY_HOST_CACHED_BIT, VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT);
    }

    return BuildMappedHostAllocationInfo(VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, 0, VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT);
}

inline VmaAllocationCreateInfo BuildBufferAllocationInfo(const BufferDesc& desc, const VkDeviceSize bufferSize)noexcept{
    VmaAllocationCreateInfo allocInfo{};
    if(desc.cpuAccess == CpuAccessMode::Write)
        allocInfo = BuildCpuAccessAllocationInfo(CpuAccessMode::Write);
    else if(desc.cpuAccess == CpuAccessMode::Read)
        allocInfo = BuildCpuAccessAllocationInfo(CpuAccessMode::Read);
    else
        allocInfo = BuildDeviceLocalAllocationInfo();

    if(bufferSize >= s_LargeBufferThreshold)
        allocInfo.flags |= VMA_ALLOCATION_CREATE_DEDICATED_MEMORY_BIT;

    return allocInfo;
}

inline VmaAllocationCreateInfo BuildStagingTextureAllocationInfo(const CpuAccessMode::Enum cpuAccess)noexcept{
    return cpuAccess == CpuAccessMode::None ? BuildDeviceLocalAllocationInfo() : BuildCpuAccessAllocationInfo(cpuAccess);
}

inline VmaAllocationCreateInfo BuildHeapAllocationInfo(const HeapDesc& desc)noexcept{
    VmaAllocationCreateInfo allocInfo{};
    allocInfo.usage = VMA_MEMORY_USAGE_UNKNOWN;

    switch(desc.type){
    case HeapType::DeviceLocal:
        allocInfo.requiredFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
        break;
    case HeapType::Upload:
        allocInfo.requiredFlags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
        allocInfo.flags = VMA_ALLOCATION_CREATE_MAPPED_BIT | VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT;
        break;
    case HeapType::Readback:
        allocInfo.requiredFlags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT;
        allocInfo.preferredFlags = VK_MEMORY_PROPERTY_HOST_CACHED_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
        allocInfo.flags = VMA_ALLOCATION_CREATE_MAPPED_BIT | VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT;
        break;
    default:
        break;
    }

    return allocInfo;
}

inline VmaAllocationCreateInfo BuildHostMappedBufferAllocationInfo()noexcept{
    return BuildMappedHostAllocationInfo(VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, 0, VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT);
}

inline b8 BuildRequiresInvalidate(const VkPhysicalDeviceMemoryProperties& memoryProperties, const u32 memoryTypeIndex)noexcept{
    if(memoryTypeIndex >= memoryProperties.memoryTypeCount)
        return true;

    const VkMemoryPropertyFlags propertyFlags = memoryProperties.memoryTypes[memoryTypeIndex].propertyFlags;
    return (propertyFlags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) != 0 && (propertyFlags & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) == 0;
}

inline VmaVulkanFunctions BuildVmaVulkanFunctions(const VulkanContext& context)noexcept{
    VmaVulkanFunctions functions{};
    functions.vkGetInstanceProcAddr = context.getInstanceProcAddr;
    functions.vkGetDeviceProcAddr = context.instanceDispatch.vkGetDeviceProcAddr;
    functions.vkGetPhysicalDeviceProperties = context.instanceDispatch.vkGetPhysicalDeviceProperties;
    functions.vkGetPhysicalDeviceMemoryProperties = context.instanceDispatch.vkGetPhysicalDeviceMemoryProperties;
    functions.vkAllocateMemory = context.deviceDispatch.vkAllocateMemory;
    functions.vkFreeMemory = context.deviceDispatch.vkFreeMemory;
    functions.vkMapMemory = context.deviceDispatch.vkMapMemory;
    functions.vkUnmapMemory = context.deviceDispatch.vkUnmapMemory;
    functions.vkFlushMappedMemoryRanges = context.deviceDispatch.vkFlushMappedMemoryRanges;
    functions.vkInvalidateMappedMemoryRanges = context.deviceDispatch.vkInvalidateMappedMemoryRanges;
    functions.vkBindBufferMemory = context.deviceDispatch.vkBindBufferMemory;
    functions.vkBindImageMemory = context.deviceDispatch.vkBindImageMemory;
    functions.vkGetBufferMemoryRequirements = context.deviceDispatch.vkGetBufferMemoryRequirements;
    functions.vkGetImageMemoryRequirements = context.deviceDispatch.vkGetImageMemoryRequirements;
    functions.vkCreateBuffer = context.deviceDispatch.vkCreateBuffer;
    functions.vkDestroyBuffer = context.deviceDispatch.vkDestroyBuffer;
    functions.vkCreateImage = context.deviceDispatch.vkCreateImage;
    functions.vkDestroyImage = context.deviceDispatch.vkDestroyImage;
    functions.vkCmdCopyBuffer = context.deviceDispatch.vkCmdCopyBuffer;
#if VMA_DEDICATED_ALLOCATION || VMA_VULKAN_VERSION >= 1001000
    functions.vkGetBufferMemoryRequirements2KHR = context.deviceDispatch.vkGetBufferMemoryRequirements2;
    functions.vkGetImageMemoryRequirements2KHR = context.deviceDispatch.vkGetImageMemoryRequirements2;
#endif
#if VMA_BIND_MEMORY2 || VMA_VULKAN_VERSION >= 1001000
    functions.vkBindBufferMemory2KHR = context.deviceDispatch.vkBindBufferMemory2;
    functions.vkBindImageMemory2KHR = context.deviceDispatch.vkBindImageMemory2;
#endif
#if VMA_GET_PHYSICAL_DEVICE_PROPERTIES2
    functions.vkGetPhysicalDeviceMemoryProperties2KHR = context.instanceDispatch.vkGetPhysicalDeviceMemoryProperties2;
    functions.vkGetPhysicalDeviceProperties2KHR = context.instanceDispatch.vkGetPhysicalDeviceProperties2;
#endif
#if VMA_KHR_MAINTENANCE4 || VMA_VULKAN_VERSION >= 1003000
    functions.vkGetDeviceBufferMemoryRequirements = context.deviceDispatch.vkGetDeviceBufferMemoryRequirements;
    functions.vkGetDeviceImageMemoryRequirements = context.deviceDispatch.vkGetDeviceImageMemoryRequirements;
#endif
#if VMA_EXTERNAL_MEMORY_WIN32
    functions.vkGetMemoryWin32HandleKHR = context.deviceDispatch.vkGetMemoryWin32HandleKHR;
#endif
    return functions;
}

inline VmaAllocator ToVmaAllocator(const VulkanAllocatorHandle allocator)noexcept{
    static_assert(sizeof(VmaAllocator) == sizeof(VulkanAllocatorHandle));
    return static_cast<VmaAllocator>(static_cast<void*>(allocator));
}

inline VulkanAllocatorHandle ToVulkanAllocatorHandle(const VmaAllocator allocator)noexcept{
    static_assert(sizeof(VulkanAllocatorHandle) == sizeof(VmaAllocator));
    return static_cast<VulkanAllocatorHandle>(static_cast<void*>(allocator));
}

inline VmaAllocation ToVmaAllocation(const VulkanAllocationHandle allocation)noexcept{
    static_assert(sizeof(VmaAllocation) == sizeof(VulkanAllocationHandle));
    return static_cast<VmaAllocation>(static_cast<void*>(allocation));
}

inline VulkanAllocationHandle ToVulkanAllocationHandle(const VmaAllocation allocation)noexcept{
    static_assert(sizeof(VulkanAllocationHandle) == sizeof(VmaAllocation));
    return static_cast<VulkanAllocationHandle>(static_cast<void*>(allocation));
}

[[nodiscard]] inline Expected<void*, VkResult> MapAllocation(const VulkanAllocatorHandle allocator, const VulkanAllocationHandle allocation){
    if(!allocation)
        return MakeUnexpected(VK_ERROR_MEMORY_MAP_FAILED);
    void* data = nullptr;
    const VkResult result = vmaMapMemory(ToVmaAllocator(allocator), ToVmaAllocation(allocation), &data);
    if(result != VK_SUCCESS)
        return MakeUnexpected(result);
    return data;
}

inline VkResult InvalidateAllocation(const VulkanAllocatorHandle allocator, const VulkanAllocationHandle allocation, const u64 offset, const u64 size){
    if(!allocation)
        return VK_ERROR_MEMORY_MAP_FAILED;
    return vmaInvalidateAllocation(ToVmaAllocator(allocator), ToVmaAllocation(allocation), offset, size);
}

inline void UnmapAllocation(const VulkanAllocatorHandle allocator, const VulkanAllocationHandle allocation){
    FOUNDATION_ASSERT(allocation);
    vmaUnmapMemory(ToVmaAllocator(allocator), ToVmaAllocation(allocation));
}

inline void UnmapTransientAllocation(const VulkanAllocatorHandle allocator, const VulkanAllocationHandle allocation, const b8 persistentlyMapped, void*& mappedMemory){
    if(mappedMemory && !persistentlyMapped){
        UnmapAllocation(allocator, allocation);
        mappedMemory = nullptr;
    }
}

[[nodiscard]] inline Expected<BufferAllocation, VkResult> CreateBufferAllocation(const VulkanAllocatorHandle allocator, const VkPhysicalDeviceMemoryProperties& memoryProperties, const VkBufferCreateInfo& bufferInfo, const VmaAllocationCreateInfo& allocInfo){
    BufferAllocation result;
    VmaAllocationInfo allocationInfo{};
    VmaAllocation vmaAllocation = nullptr;
    const VkResult res = vmaCreateBuffer(ToVmaAllocator(allocator), &bufferInfo, &allocInfo, &result.buffer, &vmaAllocation, &allocationInfo);
    if(res != VK_SUCCESS)
        return MakeUnexpected(res);

    result.allocation = ToVulkanAllocationHandle(vmaAllocation);
    result.mappedMemory = allocationInfo.pMappedData;
    result.requiresInvalidate = BuildRequiresInvalidate(memoryProperties, allocationInfo.memoryType);
    return result;
}

inline void DestroyBufferAllocation(const VulkanAllocatorHandle allocator, const b8 persistentlyMapped, VkBuffer& buffer, VulkanAllocationHandle& allocation, void*& mappedMemory){
    if(allocation){
        UnmapTransientAllocation(allocator, allocation, persistentlyMapped, mappedMemory);
        vmaDestroyBuffer(ToVmaAllocator(allocator), buffer, ToVmaAllocation(allocation));
        allocation = nullptr;
    }
    else{
        FOUNDATION_ASSERT(buffer == VK_NULL_HANDLE);
    }

    buffer = VK_NULL_HANDLE;
    mappedMemory = nullptr;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


VulkanAllocator::VulkanAllocator(const VulkanContext& context)
    : m_context(context)
    , m_nativeResources(context.objectArena)
{}

VulkanAllocator::~VulkanAllocator()noexcept{
    if(m_allocator){
        vmaDestroyAllocator(__hidden_vulkan_allocator::ToVmaAllocator(m_allocator));
        m_allocator = nullptr;
    }
}

b8 VulkanAllocator::initialize(){
    if(m_allocator)
        return true;

    VmaAllocatorCreateInfo allocatorInfo{};
    allocatorInfo.physicalDevice = m_context.physicalDevice;
    allocatorInfo.device = m_context.device;
    allocatorInfo.instance = m_context.instance;
    allocatorInfo.vulkanApiVersion = s_MinimumVersion;
    allocatorInfo.pAllocationCallbacks = m_context.allocationCallbacks;
    if(m_context.extensions.bufferDeviceAddress)
        allocatorInfo.flags |= VMA_ALLOCATOR_CREATE_BUFFER_DEVICE_ADDRESS_BIT;

    VmaVulkanFunctions vulkanFunctions = __hidden_vulkan_allocator::BuildVmaVulkanFunctions(m_context);
    allocatorInfo.pVulkanFunctions = &vulkanFunctions;
    VmaAllocator allocator = nullptr;
    VkResult res = vmaCreateAllocator(&allocatorInfo, &allocator);
    if(res != VK_SUCCESS){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to create VMA allocator: {}"), ResultToString(res));
        m_allocator = nullptr;
        return false;
    }

    m_allocator = __hidden_vulkan_allocator::ToVulkanAllocatorHandle(allocator);
    return true;
}

VkResult VulkanAllocator::createBuffer(Buffer& buffer, const VkBufferCreateInfo& bufferInfo){
    if(!m_allocator)
        return VK_ERROR_INITIALIZATION_FAILED;

    VmaAllocationCreateInfo allocInfo = __hidden_vulkan_allocator::BuildBufferAllocationInfo(buffer.m_creationDesc, bufferInfo.size);
    const auto allocation = __hidden_vulkan_allocator::CreateBufferAllocation(m_allocator, m_context.memoryProperties, bufferInfo, allocInfo);
    if(!allocation)
        return allocation.error();

    buffer.m_buffer = allocation->buffer;
    buffer.m_allocation = allocation->allocation;
    buffer.m_mappedMemory = allocation->mappedMemory;
    buffer.m_requiresInvalidate = allocation->requiresInvalidate;
    buffer.m_persistentlyMapped = buffer.m_mappedMemory != nullptr;
#if defined(NWB_DEBUG)
    if(buffer.m_creationDesc.debugName)
        vmaSetAllocationName(__hidden_vulkan_allocator::ToVmaAllocator(m_allocator), __hidden_vulkan_allocator::ToVmaAllocation(buffer.m_allocation), buffer.m_creationDesc.debugName.logText().data());
#endif
    return VK_SUCCESS;
}

void VulkanAllocator::destroyBuffer(Buffer& buffer){
    __hidden_vulkan_allocator::DestroyBufferAllocation(m_allocator, buffer.m_persistentlyMapped, buffer.m_buffer, buffer.m_allocation, buffer.m_mappedMemory);
    buffer.m_persistentlyMapped = false;
    buffer.m_requiresInvalidate = false;
}

Expected<void*, VkResult> VulkanAllocator::mapBufferMemory(Buffer& buffer){
    return __hidden_vulkan_allocator::MapAllocation(m_allocator, buffer.m_allocation);
}

void VulkanAllocator::unmapBufferMemory(Buffer& buffer){
    __hidden_vulkan_allocator::UnmapAllocation(m_allocator, buffer.m_allocation);
}

VkResult VulkanAllocator::invalidateBufferMemory(Buffer& buffer, const u64 offset, const u64 size){
    if(!buffer.m_requiresInvalidate || size == 0u)
        return VK_SUCCESS;
    return __hidden_vulkan_allocator::InvalidateAllocation(m_allocator, buffer.m_allocation, offset, size);
}

VkResult VulkanAllocator::createTexture(Texture& texture, const VkImageCreateInfo& imageInfo){
    if(!m_allocator)
        return VK_ERROR_INITIALIZATION_FAILED;

    VmaAllocationCreateInfo allocInfo = __hidden_vulkan_allocator::BuildDeviceLocalAllocationInfo();
    VmaAllocation allocation = nullptr;
    const VkResult res = vmaCreateImage(__hidden_vulkan_allocator::ToVmaAllocator(m_allocator), &imageInfo, &allocInfo, &texture.m_image, &allocation, nullptr);
    if(res == VK_SUCCESS){
        texture.m_allocation = __hidden_vulkan_allocator::ToVulkanAllocationHandle(allocation);
#if defined(NWB_DEBUG)
        if(texture.m_creationDesc.name)
            vmaSetAllocationName(__hidden_vulkan_allocator::ToVmaAllocator(m_allocator), allocation, texture.m_creationDesc.name.logText().data());
#endif
    }
    return res;
}

void VulkanAllocator::destroyTexture(Texture& texture){
    if(texture.m_allocation){
        vmaDestroyImage(__hidden_vulkan_allocator::ToVmaAllocator(m_allocator), texture.m_image, __hidden_vulkan_allocator::ToVmaAllocation(texture.m_allocation));
    }
    else{
        FOUNDATION_ASSERT(texture.m_image == VK_NULL_HANDLE);
    }

    texture.m_image = VK_NULL_HANDLE;
    texture.m_allocation = nullptr;
}

VkResult VulkanAllocator::createStagingTexture(StagingTexture& texture, const VkBufferCreateInfo& bufferInfo, const CpuAccessMode::Enum cpuAccess){
    if(!m_allocator)
        return VK_ERROR_INITIALIZATION_FAILED;

    VmaAllocationCreateInfo allocInfo = __hidden_vulkan_allocator::BuildStagingTextureAllocationInfo(cpuAccess);
    const auto allocation = __hidden_vulkan_allocator::CreateBufferAllocation(m_allocator, m_context.memoryProperties, bufferInfo, allocInfo);
    if(!allocation)
        return allocation.error();

    texture.m_buffer = allocation->buffer;
    texture.m_allocation = allocation->allocation;
    texture.m_mappedMemory = allocation->mappedMemory;
    texture.m_requiresInvalidate = allocation->requiresInvalidate;
    if(texture.m_mappedMemory)
        return VK_SUCCESS;

    destroyStagingTexture(texture);
    return VK_ERROR_MEMORY_MAP_FAILED;
}

void VulkanAllocator::destroyStagingTexture(StagingTexture& texture){
    __hidden_vulkan_allocator::DestroyBufferAllocation(m_allocator, true, texture.m_buffer, texture.m_allocation, texture.m_mappedMemory);
    texture.m_requiresInvalidate = false;
}

VkResult VulkanAllocator::invalidateStagingTextureMemory(StagingTexture& texture, const u64 offset, const u64 size){
    if(!texture.m_requiresInvalidate)
        return VK_SUCCESS;
    return __hidden_vulkan_allocator::InvalidateAllocation(m_allocator, texture.m_allocation, offset, size);
}

VkResult VulkanAllocator::allocateHeap(Heap& heap){
    if(!m_allocator)
        return VK_ERROR_INITIALIZATION_FAILED;

    VkMemoryRequirements memRequirements{};
    memRequirements.size = heap.m_desc.capacity;
    memRequirements.alignment = Max<VkDeviceSize>(m_context.physicalDeviceProperties.limits.bufferImageGranularity, 1u);
    if(heap.m_desc.type == HeapType::Readback){
        memRequirements.alignment = Max<VkDeviceSize>(memRequirements.alignment, m_context.physicalDeviceProperties.limits.nonCoherentAtomSize);
    }
    memRequirements.memoryTypeBits = VulkanDetail::BuildNonProtectedMemoryTypeBits(m_context.memoryProperties);
    if(memRequirements.memoryTypeBits == 0u)
        return VK_ERROR_FEATURE_NOT_PRESENT;

    VmaAllocationCreateInfo allocInfo = __hidden_vulkan_allocator::BuildHeapAllocationInfo(heap.m_desc);
    VmaAllocationInfo allocationInfo{};
    VmaAllocation allocation = nullptr;
    const VkResult res = vmaAllocateDedicatedMemory(__hidden_vulkan_allocator::ToVmaAllocator(m_allocator), &memRequirements, &allocInfo, nullptr, &allocation, &allocationInfo);
    if(res == VK_SUCCESS){
        heap.m_allocation = __hidden_vulkan_allocator::ToVulkanAllocationHandle(allocation);
        heap.m_memory = allocationInfo.deviceMemory;
        heap.m_memoryOffset = allocationInfo.offset;
        heap.m_memoryTypeIndex = allocationInfo.memoryType;
        heap.m_mappedMemory = allocationInfo.pMappedData;
        heap.m_requiresInvalidate = heap.m_desc.type == HeapType::Readback && __hidden_vulkan_allocator::BuildRequiresInvalidate(m_context.memoryProperties, allocationInfo.memoryType);
        if(heap.m_desc.type != HeapType::DeviceLocal && !heap.m_mappedMemory){
            freeHeap(heap);
            return VK_ERROR_MEMORY_MAP_FAILED;
        }
    }

    return res;
}

void VulkanAllocator::freeHeap(Heap& heap){
    if(heap.m_allocation){
        vmaFreeMemory(__hidden_vulkan_allocator::ToVmaAllocator(m_allocator), __hidden_vulkan_allocator::ToVmaAllocation(heap.m_allocation));
        heap.m_allocation = nullptr;
    }
    heap.m_memory = VK_NULL_HANDLE;
    heap.m_memoryOffset = 0;
    heap.m_memoryTypeIndex = UINT32_MAX;
    heap.m_mappedMemory = nullptr;
    heap.m_requiresInvalidate = false;
}

VkResult VulkanAllocator::invalidateHeapMemory(Heap& heap, const u64 offset, const u64 size){
    if(!heap.m_allocation || !heap.m_mappedMemory)
        return VK_ERROR_MEMORY_MAP_FAILED;
    if(!heap.m_requiresInvalidate)
        return VK_SUCCESS;
    return __hidden_vulkan_allocator::InvalidateAllocation(m_allocator, heap.m_allocation, offset, size);
}

VkResult VulkanAllocator::bindHeapBufferMemory(Buffer& buffer, Heap& heap, const u64 offset){
    if(!heap.m_allocation)
        return VK_ERROR_INITIALIZATION_FAILED;
    return vmaBindBufferMemory2(__hidden_vulkan_allocator::ToVmaAllocator(m_allocator), __hidden_vulkan_allocator::ToVmaAllocation(heap.m_allocation), offset, buffer.m_buffer, nullptr);
}

VkResult VulkanAllocator::bindHeapTextureMemory(Texture& texture, Heap& heap, const u64 offset){
    if(!heap.m_allocation)
        return VK_ERROR_INITIALIZATION_FAILED;
    return vmaBindImageMemory2(__hidden_vulkan_allocator::ToVmaAllocator(m_allocator), __hidden_vulkan_allocator::ToVmaAllocation(heap.m_allocation), offset, texture.m_image, nullptr);
}

Expected<BufferAllocation, VkResult> VulkanAllocator::createHostMappedBuffer(const VkBufferCreateInfo& bufferInfo){
    if(!m_allocator)
        return MakeUnexpected(VK_ERROR_INITIALIZATION_FAILED);

    VmaAllocationCreateInfo allocInfo = __hidden_vulkan_allocator::BuildHostMappedBufferAllocationInfo();
    return __hidden_vulkan_allocator::CreateBufferAllocation(m_allocator, m_context.memoryProperties, bufferInfo, allocInfo);
}

void VulkanAllocator::destroyHostMappedBuffer(VkBuffer& buffer, VulkanAllocationHandle& allocation, void*& mappedMemory)noexcept{
    __hidden_vulkan_allocator::DestroyBufferAllocation(m_allocator, true, buffer, allocation, mappedMemory);
}

void VulkanAllocator::setResourceDestructionObserver(void* const context, const GpuResourceDestructionCallback callback)noexcept{
    NothrowScopedLock lock(m_destructionObserverMutex);
    m_destructionObserverContext = callback ? context : nullptr;
    m_destructionObserver = callback;
}

u64 VulkanAllocator::allocateResourceInstanceId()noexcept{
    return m_nextResourceInstanceId.fetch_add(1u, MemoryOrder::relaxed);
}

void VulkanAllocator::notifyResourceDestroyed(const u64 resourceInstanceId)noexcept{
    if(resourceInstanceId == 0u)
        return;

    NothrowScopedLock lock(m_destructionObserverMutex);
    if(m_destructionObserver)
        m_destructionObserver(m_destructionObserverContext, resourceInstanceId);
}

b8 VulkanAllocator::tryRegisterBufferNativeIdentity(Buffer& buffer){
    const b8 registered = m_nativeResources.tryRegisterBuffer(buffer.m_buffer, buffer);
    if(registered)
        buffer.m_nativeIdentityRegistered.store(true, MemoryOrder::release);
    return registered;
}

void VulkanAllocator::unregisterBufferNativeIdentity(const VkBuffer nativeBuffer, Buffer& buffer)noexcept{
    buffer.m_nativeIdentityRegistered.store(false, MemoryOrder::release);
    m_nativeResources.unregisterBuffer(nativeBuffer, buffer);
}

b8 VulkanAllocator::tryRegisterTextureNativeIdentity(Texture& texture){
    const b8 registered = m_nativeResources.tryRegisterTexture(texture.m_image, texture);
    if(registered)
        texture.m_nativeIdentityRegistered.store(true, MemoryOrder::release);
    return registered;
}

void VulkanAllocator::unregisterTextureNativeIdentity(const VkImage nativeImage, Texture& texture)noexcept{
    texture.m_nativeIdentityRegistered.store(false, MemoryOrder::release);
    m_nativeResources.unregisterTexture(nativeImage, texture);
}

b8 VulkanAllocator::isTextureNativeIdentityRegistered(const VkImage nativeImage, const Texture& texture)const noexcept{
    return m_nativeResources.isTextureRegistered(nativeImage, texture);
}

void VulkanAllocator::registerBufferDeviceAddress(Buffer& buffer){
    if(buffer.m_deviceAddress == 0u || buffer.m_creationDesc.byteSize == 0u)
        return;
    m_nativeResources.registerBufferDeviceAddress(buffer.m_deviceAddress, buffer.m_creationDesc.byteSize, buffer);
    buffer.m_deviceAddressRegistered.store(true, MemoryOrder::release);
}

void VulkanAllocator::unregisterBufferDeviceAddress(Buffer& buffer)noexcept{
    if(!buffer.m_deviceAddressRegistered.exchange(false, MemoryOrder::acq_rel))
        return;
    m_nativeResources.unregisterBufferDeviceAddress(buffer);
}

b8 VulkanAllocator::resolveBufferDeviceAddress(const u64 deviceAddress, BufferHandle& outBuffer, u64& outByteOffset)const noexcept{
    Buffer* retained = nullptr;
    if(!m_nativeResources.resolveBufferDeviceAddress(deviceAddress, retained, outByteOffset) || !retained)
        return false;
    outBuffer = BufferHandle(retained, BufferHandle::deleter_type(&m_context.objectArena), s_AdoptRef);
    return true;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

