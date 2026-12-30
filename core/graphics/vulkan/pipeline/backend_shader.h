// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <core/graphics/vulkan/backend_forward.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class Shader final : public RefCounter<GraphicsResource>{
    friend class Device;
    friend class CommandList;


public:
    Shader(const VulkanContext& context)noexcept;
    virtual ~Shader()noexcept override;


public:
    [[nodiscard]] const ShaderDesc& getDescription()const noexcept{ return m_desc; }

    void getBytecode(const void*& outBytecode, usize& outSize)const noexcept{
        outBytecode = m_spirvWords.data();
        outSize = m_spirvWords.size() * sizeof(u32);
    }


private:
    [[nodiscard]] VkSpecializationInfo makeSpecializationInfo()const noexcept;


private:
    ShaderDesc m_desc;
    VkShaderModule m_shaderModule = VK_NULL_HANDLE;

    Vector<u32, Alloc::GlobalArena> m_spirvWords;
    AStringView m_entryPointName;
    usize m_entryPointByteOffset = 0u;
    usize m_entryPointLength = 0u;

    Vector<VkSpecializationMapEntry, Alloc::GlobalArena> m_specializationEntries;
    Vector<u32, Alloc::GlobalArena> m_specializationData;

    const VulkanContext& m_context;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

