// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <core/graphics/vulkan/buffer/backend_buffer.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class OpacityMicromap final : public RefCounter<GraphicsResource>{
    friend class Device;
    friend class CommandList;
    friend class TrackedCommandBuffer;


public:
    OpacityMicromap(const VulkanContext& context)noexcept;
    virtual ~OpacityMicromap()noexcept override;


public:
    [[nodiscard]] const RayTracingOpacityMicromapDesc& getDescription()const noexcept{ return m_desc; }

    [[nodiscard]] u64 getDeviceAddress()const noexcept{ return m_deviceAddress; }
    [[nodiscard]] Buffer* getDataBuffer()const noexcept{ return m_dataBuffer.get(); }
    [[nodiscard]] VkMicromapEXT getMicromap()const noexcept{ return m_micromap; }
    [[nodiscard]] u32 getMaxOpacity2StateSubdivisionLevel()const noexcept{ return m_maxOpacity2StateSubdivisionLevel; }
    [[nodiscard]] u32 getMaxOpacity4StateSubdivisionLevel()const noexcept{ return m_maxOpacity4StateSubdivisionLevel; }


private:
    RayTracingOpacityMicromapDesc m_desc;
    BufferHandle m_dataBuffer;
    VkMicromapEXT m_micromap = VK_NULL_HANDLE;
    u64 m_deviceAddress = 0;

    const VulkanContext& m_context;
    Atomic<b8> m_acceptedConstructed{ false };
    u32 m_maxOpacity2StateSubdivisionLevel = 0u;
    u32 m_maxOpacity4StateSubdivisionLevel = 0u;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

