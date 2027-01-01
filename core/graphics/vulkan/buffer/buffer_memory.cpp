// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "buffer_resource_detail.h"

#include <core/graphics/vulkan/backend.h>
#include <core/graphics/vulkan/arena_names.h>
#include <core/common/log.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


Expected<void*> Device::mapBuffer(Buffer& buffer, const CpuAccessMode::Enum requestedAccess){
    return mapBufferInternal(buffer, requestedAccess, 0u, VK_WHOLE_SIZE);
}

void Device::unmapBuffer(Buffer& buffer){
    if(&buffer.m_context != &m_context || &buffer.m_allocator != &m_allocator){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to unmap buffer: buffer belongs to another device"));
        return;
    }
    if(!buffer.m_managed){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to unmap buffer: native buffer memory is not managed by this device"));
        return;
    }
    if(buffer.m_buffer == VK_NULL_HANDLE){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to unmap buffer: native buffer is null"));
        return;
    }
    const auto effectiveAccess = VulkanDetail::TryResolveBufferCpuAccess(buffer.m_creationDesc.cpuAccess);
    if(!effectiveAccess || *effectiveAccess == CpuAccessMode::None){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to unmap buffer: buffer was created without CPU access"));
        return;
    }

    ScopedLock resourceLock(buffer.m_memoryBindingMutex);
    if(buffer.m_creationDesc.isVirtual){
        if(!buffer.m_boundHeap || buffer.m_heapBindingRange.size == 0u || !buffer.m_mappedMemory){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to unmap buffer: virtual buffer has no mapped heap binding"));
            return;
        }

        Heap& heap = *buffer.m_boundHeap.get();
        ScopedLock heapLock(heap.m_bindingMutex);
        if(&heap.m_context != &m_context || &heap.m_allocator != &m_allocator || !heap.m_allocation || !heap.m_mappedMemory || !VulkanDetail::IsBufferHeapTypeCompatible(buffer.m_creationDesc.cpuAccess, heap.m_desc.type)){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to unmap buffer: virtual buffer heap binding is invalid"));
            return;
        }
        return;
    }

    if(buffer.m_allocation == nullptr || !buffer.m_mappedMemory){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to unmap buffer: buffer memory is not mapped"));
        return;
    }

    if(!buffer.m_persistentlyMapped){
        buffer.m_allocator.unmapBufferMemory(buffer);
        buffer.m_mappedMemory = nullptr;
    }
}

Expected<MemoryRequirements> Device::getBufferMemoryRequirements(Buffer& buffer){
    if(&buffer.m_context != &m_context || &buffer.m_allocator != &m_allocator){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to get buffer memory requirements: buffer belongs to another device"));
        return MakeUnexpected(Failure{});
    }
    if(!buffer.m_managed || !buffer.m_creationDesc.isVirtual || buffer.m_allocation != nullptr){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to get buffer memory requirements: buffer is not a managed virtual buffer"));
        return MakeUnexpected(Failure{});
    }
    if(buffer.m_buffer == VK_NULL_HANDLE){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to get buffer memory requirements: native buffer is null"));
        return MakeUnexpected(Failure{});
    }

    ScopedLock resourceLock(buffer.m_memoryBindingMutex);

    VkBufferMemoryRequirementsInfo2 requirementsInfo{};
    requirementsInfo.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_REQUIREMENTS_INFO_2;
    requirementsInfo.buffer = buffer.m_buffer;
    VkMemoryRequirements2 memoryRequirements{};
    memoryRequirements.sType = VK_STRUCTURE_TYPE_MEMORY_REQUIREMENTS_2;
    m_context.deviceDispatch.vkGetBufferMemoryRequirements2(m_context.device, &requirementsInfo, &memoryRequirements);

    const MemoryRequirements nativeRequirements{ .size = memoryRequirements.memoryRequirements.size, .alignment = memoryRequirements.memoryRequirements.alignment, };
    const auto result = VulkanDetail::TryBuildBufferHeapRequirements(nativeRequirements, buffer.m_creationDesc.cpuAccess, m_context.physicalDeviceProperties.limits.nonCoherentAtomSize);
    if(!result){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to get buffer memory requirements: padded requirements overflow"));
        return MakeUnexpected(result.error());
    }
    return *result;
}

b8 Device::bindBufferMemory(Buffer& buffer, Heap& heap, u64 offset){
    if(&buffer.m_context != &m_context || &buffer.m_allocator != &m_allocator){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to bind buffer memory: buffer belongs to another device"));
        return false;
    }
    if(!buffer.m_managed || !buffer.m_creationDesc.isVirtual || buffer.m_allocation != nullptr){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to bind buffer memory: buffer is not a managed virtual buffer"));
        return false;
    }
    if(buffer.m_buffer == VK_NULL_HANDLE){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to bind buffer memory: native buffer is null"));
        return false;
    }

    Heap& memoryHeap = heap;
    if(&memoryHeap.m_context != &m_context || &memoryHeap.m_allocator != &m_allocator){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to bind buffer memory: heap belongs to another device"));
        return false;
    }
    if(memoryHeap.m_allocation == nullptr || memoryHeap.m_memory == VK_NULL_HANDLE){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to bind buffer memory: heap is invalid"));
        return false;
    }
    HeapHandle retainedHeap(&heap, HeapHandle::deleter_type(&memoryHeap.m_context.objectArena));
    ScopedLock resourceLock(buffer.m_memoryBindingMutex);
    if(buffer.m_boundHeap){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to bind buffer memory: buffer memory was already bound"));
        return false;
    }
    if(!VulkanDetail::IsBufferHeapTypeCompatible(buffer.m_creationDesc.cpuAccess, memoryHeap.m_desc.type)){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to bind buffer memory: CPU access is incompatible with heap type"));
        return false;
    }

    VkMemoryDedicatedRequirements dedicatedRequirements{};
    dedicatedRequirements.sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_REQUIREMENTS;
    VkMemoryRequirements2 memoryRequirements{};
    memoryRequirements.sType = VK_STRUCTURE_TYPE_MEMORY_REQUIREMENTS_2;
    memoryRequirements.pNext = &dedicatedRequirements;
    VkBufferMemoryRequirementsInfo2 requirementsInfo{};
    requirementsInfo.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_REQUIREMENTS_INFO_2;
    requirementsInfo.buffer = buffer.m_buffer;
    m_context.deviceDispatch.vkGetBufferMemoryRequirements2(m_context.device, &requirementsInfo, &memoryRequirements);

    const MemoryRequirements nativeRequirements{ .size = memoryRequirements.memoryRequirements.size, .alignment = memoryRequirements.memoryRequirements.alignment, };
    const auto bindingRequirements = VulkanDetail::TryBuildBufferHeapRequirements(nativeRequirements, buffer.m_creationDesc.cpuAccess, m_context.physicalDeviceProperties.limits.nonCoherentAtomSize);
    if(!bindingRequirements){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to bind buffer memory: padded requirements overflow"));
        return false;
    }
    memoryRequirements.memoryRequirements.size = bindingRequirements->size;
    memoryRequirements.memoryRequirements.alignment = bindingRequirements->alignment;

    {
        ScopedLock heapLock(memoryHeap.m_bindingMutex);
        if(memoryHeap.m_desc.type != HeapType::DeviceLocal && !memoryHeap.m_mappedMemory){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to bind buffer memory: CPU-visible heap is not mapped"));
            return false;
        }
        const auto bindingRange = validateHeapMemoryBinding(memoryHeap, memoryRequirements.memoryRequirements, dedicatedRequirements, offset, VulkanDetail::HeapBindingResourceClass::Buffer, FOUNDATION_TEXT("bind buffer memory"), VulkanArenaScope::s_BufferResourceLabel);
        if(!bindingRange)
            return false;

        const Heap::BindingReservation reservation{
            .owner = MakeNotNull<const void*>(&buffer),
            .range = *bindingRange,
            .resourceClass = VulkanDetail::HeapBindingResourceClass::Buffer,
        };
        memoryHeap.m_bindingReservations.push_back(reservation);

        const VkResult res = m_allocator.bindHeapBufferMemory(buffer, memoryHeap, offset);
        if(res != VK_SUCCESS){
            memoryHeap.m_bindingReservations.pop_back();
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to bind buffer memory: {}"), ResultToString(res));
            return false;
        }
        buffer.m_heapBindingRange = *bindingRange;
        if(memoryHeap.m_desc.type != HeapType::DeviceLocal){
            buffer.m_mappedMemory = static_cast<u8*>(memoryHeap.m_mappedMemory) + bindingRange->localOffset;
            buffer.m_persistentlyMapped = true;
        }
        buffer.m_boundHeap = Move(retainedHeap);
    }
    if(m_context.extensions.bufferDeviceAddress){
        VkBufferDeviceAddressInfo addressInfo{};
        addressInfo.sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO;
        addressInfo.buffer = buffer.m_buffer;
        buffer.m_deviceAddress = m_context.deviceDispatch.vkGetBufferDeviceAddress(m_context.device, &addressInfo);
        m_allocator.registerBufferDeviceAddress(buffer);
    }

    return true;
}

b8 Device::isBufferReadyForGpuUse(Buffer* bufferResource, const VkBufferUsageFlags requiredUsage)const noexcept{
    if(!bufferResource)
        return false;

    Buffer& buffer = *bufferResource;
    if(&buffer.m_context != &m_context || &buffer.m_allocator != &m_allocator)
        return false;
    FOUNDATION_ASSERT(buffer.descriptionMatchesCreation());
    FOUNDATION_ASSERT(VulkanBufferDetail::IsBufferUsageConsistent(m_context, buffer.m_creationDesc, buffer.m_managed, buffer.m_bufferInfo.usage));
    if((buffer.m_bufferInfo.usage & requiredUsage) != requiredUsage)
        return false;
    if(buffer.m_managed && !buffer.m_creationDesc.isVirtual){
        if(!buffer.m_gpuReady.load(MemoryOrder::acquire))
            return false;
        if((requiredUsage & VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT) && buffer.m_deviceAddress == 0u)
            return false;
        return true;
    }

    NothrowScopedLock resourceLock(buffer.m_memoryBindingMutex);
    if((requiredUsage & VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT) && buffer.m_deviceAddress == 0u)
        return false;
    if(buffer.m_buffer == VK_NULL_HANDLE)
        return false;
    if(!buffer.m_nativeIdentityRegistered.load(MemoryOrder::acquire))
        return false;
    if(!buffer.m_managed)
        return true;

    if(buffer.m_allocation || !buffer.m_boundHeap || buffer.m_heapBindingRange.size == 0u)
        return false;

    Heap& heap = *buffer.m_boundHeap.get();
    NothrowScopedLock heapLock(heap.m_bindingMutex);
    return &heap.m_context == &m_context && &heap.m_allocator == &m_allocator && heap.m_allocation != nullptr && heap.m_memory != VK_NULL_HANDLE;
}

b8 Device::readMappedBufferBytes(Buffer& buffer, void* const outData, const usize byteSize, const u64 srcOffsetBytes){
    const u64 bufferByteSize = buffer.getDescription().byteSize;
    if(srcOffsetBytes > bufferByteSize || byteSize > bufferByteSize - srcOffsetBytes){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to read mapped buffer: requested byte range exceeds buffer size"));
        return false;
    }
    if(byteSize > 0u && !outData){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to read mapped buffer: output destination is null"));
        return false;
    }

    const Expected<void*> mapped = mapBufferInternal(buffer, CpuAccessMode::Read, srcOffsetBytes, static_cast<u64>(byteSize));
    if(!mapped)
        return false;
    if(!*mapped){
        unmapBuffer(buffer);
        return false;
    }
    if(byteSize > 0u)
        FOUNDATION_MEMCPY(outData, byteSize, static_cast<const u8*>(*mapped) + srcOffsetBytes, byteSize);
    unmapBuffer(buffer);
    return true;
}

b8 Device::writeMappedBufferBytes(Buffer& buffer, const void* const data, const usize byteSize, const u64 dstOffsetBytes){
    const u64 bufferByteSize = buffer.getDescription().byteSize;
    if(dstOffsetBytes > bufferByteSize || byteSize > bufferByteSize - dstOffsetBytes){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to write mapped buffer: requested byte range exceeds buffer size"));
        return false;
    }
    if(byteSize > 0u && !data){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to write mapped buffer: input source is null"));
        return false;
    }

    const Expected<void*> mapped = mapBufferInternal(buffer, CpuAccessMode::Write, dstOffsetBytes, static_cast<u64>(byteSize));
    if(!mapped)
        return false;
    if(!*mapped){
        unmapBuffer(buffer);
        return false;
    }
    if(byteSize > 0u){
        const auto destination = MakeNotNull(static_cast<u8*>(*mapped) + dstOffsetBytes);
        const auto source = MakeNotNull(static_cast<const u8*>(data));
        usize offset = 0u;
#if defined(FOUNDATION_PLATFORM_LINUX) && defined(FOUNDATION_HAS_SSE2)
        constexpr usize s_PageOffsetMask = 4096u - 1u;
        constexpr usize s_AliasWindowBytes = 256u;
        constexpr usize s_UploadChunkBytes = 32u * 1024u;
        constexpr usize s_MaxChunkedUploadBytes = 3u * 1024u * 1024u;

        const usize separation = reinterpret_cast<usize>(destination.get()) - reinterpret_cast<usize>(source.get());
        if(byteSize <= s_MaxChunkedUploadBytes && (separation & s_PageOffsetMask) < s_AliasWindowBytes){
            while(byteSize - offset > s_UploadChunkBytes){
                FOUNDATION_MEMCPY(destination.get() + offset, s_UploadChunkBytes, source.get() + offset, s_UploadChunkBytes);
                offset += s_UploadChunkBytes;
            }
        }
#endif
        FOUNDATION_MEMCPY(destination.get() + offset, byteSize - offset, source.get() + offset, byteSize - offset);
    }
    unmapBuffer(buffer);
    return true;
}

Expected<void*> Device::mapBufferInternal(Buffer& buffer, const CpuAccessMode::Enum requestedAccess, const u64 invalidateOffsetBytes, const u64 invalidateSizeBytes){
    if(requestedAccess != CpuAccessMode::Read && requestedAccess != CpuAccessMode::Write){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to map buffer: invalid CPU access mode"));
        return MakeUnexpected(Failure{});
    }

    if(&buffer.m_context != &m_context || &buffer.m_allocator != &m_allocator){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to map buffer: buffer belongs to another device"));
        return MakeUnexpected(Failure{});
    }
    if(!buffer.m_managed){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to map buffer: native buffer memory is not managed by this device"));
        return MakeUnexpected(Failure{});
    }
    if(buffer.m_buffer == VK_NULL_HANDLE){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to map buffer: native buffer is null"));
        return MakeUnexpected(Failure{});
    }
    const auto effectiveAccess = VulkanDetail::TryResolveBufferCpuAccess(buffer.m_creationDesc.cpuAccess);
    if(!effectiveAccess || *effectiveAccess == CpuAccessMode::None){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to map buffer: buffer was created without CPU access"));
        return MakeUnexpected(Failure{});
    }
    if(requestedAccess != *effectiveAccess){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to map buffer: requested access does not match the buffer CPU access"));
        return MakeUnexpected(Failure{});
    }

    NothrowScopedLock resourceLock(buffer.m_memoryBindingMutex);
    if(buffer.m_creationDesc.isVirtual){
        if(!buffer.m_boundHeap || buffer.m_heapBindingRange.size == 0u || !buffer.m_mappedMemory){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to map buffer: virtual buffer has no mapped heap binding"));
            return MakeUnexpected(Failure{});
        }

        Heap& heap = *buffer.m_boundHeap.get();
        ScopedLock heapLock(heap.m_bindingMutex);
        if(&heap.m_context != &m_context || &heap.m_allocator != &m_allocator || !heap.m_allocation || !heap.m_mappedMemory || !VulkanDetail::IsBufferHeapTypeCompatible(buffer.m_creationDesc.cpuAccess, heap.m_desc.type)){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to map buffer: virtual buffer heap binding is invalid"));
            return MakeUnexpected(Failure{});
        }

        if(*effectiveAccess == CpuAccessMode::Read && invalidateSizeBytes != 0u){
            u64 heapInvalidateOffset = buffer.m_heapBindingRange.localOffset;
            u64 heapInvalidateSize = buffer.m_heapBindingRange.size;
            if(invalidateSizeBytes != VK_WHOLE_SIZE){
                if(invalidateOffsetBytes > buffer.m_heapBindingRange.size || invalidateSizeBytes > buffer.m_heapBindingRange.size - invalidateOffsetBytes){
                    NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to invalidate readback heap mapping: requested byte range exceeds binding size"));
                    return MakeUnexpected(Failure{});
                }
                heapInvalidateOffset += invalidateOffsetBytes;
                heapInvalidateSize = invalidateSizeBytes;
            }
            const VkResult res = m_allocator.invalidateHeapMemory(heap, heapInvalidateOffset, heapInvalidateSize);
            if(res != VK_SUCCESS){
                NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to invalidate readback heap mapping: {}"), ResultToString(res));
                return MakeUnexpected(Failure{});
            }
        }
        return buffer.m_mappedMemory;
    }

    if(buffer.m_allocation == nullptr){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to map buffer: buffer has no allocation"));
        return MakeUnexpected(Failure{});
    }

    auto invalidateReadRange = [&]() -> b8{
        if(*effectiveAccess != CpuAccessMode::Read || invalidateSizeBytes == 0u)
            return true;

        const VkResult res = m_allocator.invalidateBufferMemory(buffer, invalidateOffsetBytes, invalidateSizeBytes);
        if(res != VK_SUCCESS){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to invalidate readback buffer mapping: {}"), ResultToString(res));
            return false;
        }
        return true;
    };

    if(buffer.m_mappedMemory){
        if(!invalidateReadRange())
            return MakeUnexpected(Failure{});
        return buffer.m_mappedMemory;
    }

    const auto data = m_allocator.mapBufferMemory(buffer);
    if(!data){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to map buffer memory: {}"), ResultToString(data.error()));
        return MakeUnexpected(Failure{});
    }

    buffer.m_mappedMemory = *data;
    if(!invalidateReadRange()){
        m_allocator.unmapBufferMemory(buffer);
        buffer.m_mappedMemory = nullptr;
        return MakeUnexpected(Failure{});
    }
    return *data;
}

Expected<VulkanDetail::HeapBindingRange> Device::validateHeapMemoryBinding(
    const Heap& heap,
    const VkMemoryRequirements& memoryRequirements,
    const VkMemoryDedicatedRequirements& dedicatedRequirements,
    const u64 offset,
    const VulkanDetail::HeapBindingResourceClass::Enum resourceClass,
    TStringView operationName,
    TStringView resourceName
)const{
    if(&heap.m_context != &m_context || &heap.m_allocator != &m_allocator){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to {}: heap belongs to another device"), operationName);
        return MakeUnexpected(Failure{});
    }
    if(heap.m_allocation == nullptr || heap.m_memory == VK_NULL_HANDLE){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to {}: heap is invalid"), operationName);
        return MakeUnexpected(Failure{});
    }
    if(!VulkanDetail::AllowsGenericHeapBinding(dedicatedRequirements)){
        NWB_LOGGER_WARNING(FOUNDATION_TEXT("Vulkan: Failed to {}: the {} requires a dedicated allocation"), operationName, resourceName);
        return MakeUnexpected(Failure{});
    }
    if(!VulkanDetail::IsHeapMemoryTypeCompatible(m_context.memoryProperties, heap.m_memoryTypeIndex, memoryRequirements.memoryTypeBits)){
        NWB_LOGGER_WARNING(FOUNDATION_TEXT("Vulkan: Failed to {}: heap memory type is incompatible with the {}"), operationName, resourceName);
        return MakeUnexpected(Failure{});
    }
    const auto range = VulkanDetail::TryBuildHeapBindingRange(heap.m_desc.capacity, heap.m_memoryOffset, offset, memoryRequirements.size, memoryRequirements.alignment);
    if(!range){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to {}: offset {} size {} is misaligned or outside heap capacity {}"), operationName, offset, static_cast<u64>(memoryRequirements.size), heap.m_desc.capacity);
        return MakeUnexpected(Failure{});
    }
    const u64 granularity = Max<u64>(m_context.physicalDeviceProperties.limits.bufferImageGranularity, 1u);
    for(const Heap::BindingReservation& reservation : heap.m_bindingReservations){
        if(!VulkanDetail::HeapBindingRangesConflict(reservation.range, reservation.resourceClass, *range, resourceClass, granularity))
            continue;

        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to {}: the {} heap range conflicts with a live binding"), operationName, resourceName);
        return MakeUnexpected(Failure{});
    }

    return *range;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

