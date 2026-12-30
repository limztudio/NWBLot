// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <core/graphics/vulkan/context/backend_core_context.h>
#include <core/graphics/vulkan/context/backend_resource_context.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


using PipelineShaderStageVector = Vector<VkPipelineShaderStageCreateInfo, Alloc::ScratchArena>;
using PipelineSpecializationInfoVector = Vector<VkSpecializationInfo, Alloc::ScratchArena>;
using PipelineRequiredSubgroupSizeInfoVector = Vector<VkPipelineShaderStageRequiredSubgroupSizeCreateInfo, Alloc::ScratchArena>;

struct CreatedPipelineLayout{
    VkPipelineLayout layout = VK_NULL_HANDLE;
    u32 pushConstantByteSize = 0u;
    b8 ownsLayout = false;
};

struct PipelineBindingState{
    BindingLayoutVector bindingLayoutsAtCreation;
    Array<u32, s_MaxBindingLayouts> bindingLayoutSetIndicesAtCreation{};
    VkPipelineLayout pipelineLayout = VK_NULL_HANDLE;
    u32 pushConstantByteSize = 0;
    b8 ownsPipelineLayout = false;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace VulkanDetail{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


inline void DestroyPipelineResource(const VulkanContext& context, PipelineBindingState& state, VkPipeline& pipeline){
    DestroyPipelineAndOwnedLayout(context, pipeline, state.pipelineLayout, state.ownsPipelineLayout);
}

inline Object GetPipelineNativeHandle(const VkPipeline pipeline, const ObjectType objectType)noexcept{
    if(objectType == ObjectTypes::s_Pipeline)
        return Object(pipeline);
    return Object(nullptr);
}

template<typename PipelineCreateInfoT>
inline void AttachPipelineBindingState(PipelineCreateInfoT& pipelineInfo, const PipelineBindingState& bindingState, const void* next = nullptr)noexcept{
    pipelineInfo.pNext = next;
    pipelineInfo.layout = bindingState.pipelineLayout;
    pipelineInfo.flags |= VK_PIPELINE_CREATE_DESCRIPTOR_BUFFER_BIT_EXT;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class GraphicsPipeline final : public RefCounter<GraphicsResource>, public PipelineBindingState{
    friend class Device;
    friend class CommandList;


public:
    GraphicsPipeline(const VulkanContext& context)noexcept;
    virtual ~GraphicsPipeline()noexcept override;


public:
    [[nodiscard]] const GraphicsPipelineDesc& getDescription()const noexcept{ return m_desc; }

    [[nodiscard]] u16 getDeviceGeneration()const noexcept{ return m_context.deviceGeneration; }

    [[nodiscard]] const FramebufferInfo& getFramebufferInfo()const noexcept{ return m_framebufferInfo; }
    [[nodiscard]] virtual Object getNativeHandle(ObjectType objectType)noexcept override;


private:
    GraphicsPipelineDesc m_desc;
    FramebufferInfo m_framebufferInfo;
    VkPipeline m_pipeline = VK_NULL_HANDLE;

    const VulkanContext& m_context;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class ComputePipeline final : public RefCounter<GraphicsResource>, public PipelineBindingState{
    friend class Device;
    friend class CommandList;


public:
    ComputePipeline(const VulkanContext& context)noexcept;
    virtual ~ComputePipeline()noexcept override;


public:
    [[nodiscard]] const ComputePipelineDesc& getDescription()const noexcept{ return m_desc; }

    [[nodiscard]] u16 getDeviceGeneration()const noexcept{ return m_context.deviceGeneration; }
    [[nodiscard]] virtual Object getNativeHandle(ObjectType objectType)noexcept override;


private:
    ComputePipelineDesc m_desc;
    VkPipeline m_pipeline = VK_NULL_HANDLE;

    const VulkanContext& m_context;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class MeshletPipeline final : public RefCounter<GraphicsResource>, public PipelineBindingState{
    friend class Device;
    friend class CommandList;


public:
    MeshletPipeline(const VulkanContext& context)noexcept;
    virtual ~MeshletPipeline()noexcept override;


public:
    [[nodiscard]] const MeshletPipelineDesc& getDescription()const noexcept{ return m_desc; }

    [[nodiscard]] u16 getDeviceGeneration()const noexcept{ return m_context.deviceGeneration; }

    [[nodiscard]] const FramebufferInfo& getFramebufferInfo()const noexcept{ return m_framebufferInfo; }
    [[nodiscard]] virtual Object getNativeHandle(ObjectType objectType)noexcept override;


private:
    MeshletPipelineDesc m_desc;
    FramebufferInfo m_framebufferInfo;
    VkPipeline m_pipeline = VK_NULL_HANDLE;

    const VulkanContext& m_context;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

