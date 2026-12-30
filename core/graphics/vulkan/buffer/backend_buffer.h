// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <core/graphics/vulkan/context/backend_core_context.h>
#include <core/graphics/vulkan/context/backend_resource_context.h>
#include <core/graphics/vulkan/memory/heap_binding_contract.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class Buffer final : public RefCounter<GraphicsResource>{
    friend class Device;
    friend class CommandList;
    friend class CommandBufferResourceReferences;
    friend class DescriptorBufferManager;
    friend class GpuDescriptorHeap;
    friend class StateTracker;
    friend class TrackedCommandBuffer;
    friend class VulkanAllocator;
    friend class UploadManager;
    friend class GraphUploadStagingPool;
    friend class ShaderTable;

    friend VkDeviceAddress VulkanDetail::GetBufferDeviceAddress(Buffer* bufferResource, u64 offset)noexcept;


public:
    Buffer(const VulkanContext& context, const BufferDesc& creationDesc, const VkBufferCreateInfo& bufferInfo, b8 initialStateKnown, VulkanAllocator& allocator);
    virtual ~Buffer()noexcept override;


public:
    [[nodiscard]] const BufferDesc& getDescription()const noexcept{ return m_desc; }

    [[nodiscard]] const BufferDesc& getCreationDescription()const noexcept{ return m_creationDesc; }
    [[nodiscard]] b8 descriptionMatchesCreation()const noexcept;
    [[nodiscard]] GpuVirtualAddress getGpuVirtualAddress()const noexcept{ return m_deviceAddress; }

    [[nodiscard]] u16 getDeviceGeneration()const noexcept{ return m_context.deviceGeneration; }
    [[nodiscard]] u64 getResourceInstanceId()const noexcept{ return m_resourceInstanceId; }
    [[nodiscard]] ResourceQueueAdmissionSnapshot getQueueAdmissionSnapshot()const noexcept{
        return ResourceQueueAdmissionSnapshot{
            .queueFamilyIndices = m_bufferQueueFamilyIndices.empty() ? nullptr : m_bufferQueueFamilyIndices.data(),
            .queueFamilyIndexCount = static_cast<u32>(m_bufferQueueFamilyIndices.size()),
            .admittedQueueClasses = m_creationDesc.queueSharing,
            .usesConcurrentSharing = m_bufferInfo.sharingMode == VK_SHARING_MODE_CONCURRENT,
        };
    }
    [[nodiscard]] ResourceStates::Mask resolveTaskGraphImportInitialState()const noexcept;
    virtual Object getNativeHandle(ObjectType objectType)noexcept override;


private:
    [[nodiscard]] b8 isRetainedStateKnown()const noexcept{ return m_creationDesc.keepInitialState && m_retainedStateKnown.load(MemoryOrder::acquire); }
    void setRetainedStateKnown(b8 known)noexcept;


private:
    BufferDesc m_desc;
    const BufferDesc m_creationDesc;

    VkBuffer m_buffer = VK_NULL_HANDLE;
    VulkanAllocationHandle m_allocation = nullptr;
    const Vector<u32, Alloc::GlobalArena> m_bufferQueueFamilyIndices;
    const VkBufferCreateInfo m_bufferInfo{};
    u64 m_deviceAddress = 0;
    void* m_mappedMemory = nullptr;
    HeapHandle m_boundHeap;
    VulkanDetail::HeapBindingRange m_heapBindingRange;
    Futex m_memoryBindingMutex;
    Atomic<b8> m_retainedStateKnown = false;
    Atomic<b8> m_nativeIdentityRegistered{ false };
    Atomic<b8> m_deviceAddressRegistered{ false };
    Atomic<b8> m_gpuReady{ false };

    const b8 m_creationInitialStateKnown;
    b8 m_persistentlyMapped = false;
    b8 m_requiresInvalidate = false;
    b8 m_managed = true;
    const u64 m_resourceInstanceId;
    const VulkanContext& m_context;
    VulkanAllocator& m_allocator;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

