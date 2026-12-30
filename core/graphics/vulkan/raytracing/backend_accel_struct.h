// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <core/graphics/vulkan/buffer/backend_buffer.h>
#include <core/graphics/vulkan/raytracing/accel_struct_build_journal.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class AccelStruct final : public RefCounter<GraphicsResource>{
    friend class Device;
    friend class CommandList;
    friend class DescriptorBufferManager;
    friend class GpuDescriptorHeap;
    friend class TrackedCommandBuffer;
    friend class AccelStructBuildJournal;


public:
    AccelStruct(const VulkanContext& context, ResourceQueueSharing::Mask creationQueueSharing = ResourceQueueSharing::Exclusive)noexcept;
    virtual ~AccelStruct()noexcept override;


public:
    [[nodiscard]] const RayTracingAccelStructDesc& getDescription()const noexcept{ return m_desc; }

    [[nodiscard]] ResourceQueueSharing::Mask getCreationQueueSharing()const noexcept{ return m_creationQueueSharing; }

    [[nodiscard]] b8 queueSharingMatchesCreation()const noexcept{ return m_desc.queueSharing == m_creationQueueSharing; }

    [[nodiscard]] u16 getDeviceGeneration()const noexcept{ return m_context.deviceGeneration; }

    [[nodiscard]] u64 getDeviceAddress()const noexcept{ return m_deviceAddress; }
    [[nodiscard]] Buffer* getBackingBuffer()const noexcept{ return m_buffer.get(); }
    [[nodiscard]] const BufferHandle& getBackingBufferHandle()const noexcept{ return m_buffer; }
    [[nodiscard]] virtual Object getNativeHandle(ObjectType objectType)noexcept override;


private:
    [[nodiscard]] GlobalUniquePtr<AccelStructBuildSignatureRole> acquireBuildSignatureRole();
    void collectRetiredBuildSignatureRoles()noexcept;
    void retireBuildSignatureRole(AccelStructBuildSignatureRole& role)noexcept;


private:
    RayTracingAccelStructDesc m_desc;
    VkAccelerationStructureKHR m_accelStruct = VK_NULL_HANDLE;
    BufferHandle m_buffer;
    u64 m_deviceAddress = 0;
    mutable Futex m_memoryBindingMutex;
    mutable Futex m_acceptedBuildSignatureMutex;
    AccelStructBuildSignatureRole* m_acceptedBuildSignatureRole = nullptr;
    AccelStructBuildSignatureRole* m_retiredBuildSignatureRoles = nullptr;

    const VulkanContext& m_context;
    const ResourceQueueSharing::Mask m_creationQueueSharing;
    Atomic<b8> m_gpuReady{ false };
    b8 m_isTopLevelAtCreation = false;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

