// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include <core/graphics/vulkan/backend.h>
#include "resource_bindings_detail.h"

#include <core/common/log.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


Expected<CreatedPipelineLayout> Device::createPipelineLayoutForBindingLayouts(const Span<const BindingLayoutHandle> bindingLayouts, TStringView operationName, Alloc::ScratchArena& scratchArena)const{
    CreatedPipelineLayout result;

    if(bindingLayouts.empty()){
        const auto pipelineLayout = VulkanDetail::CreatePipelineLayout(m_context, {}, 0u, operationName);
        if(!pipelineLayout)
            return MakeUnexpected(Failure{});
        result.layout = *pipelineLayout;

        result.ownsLayout = true;
        return result;
    }

    Vector<VkDescriptorSetLayout, Alloc::ScratchArena> descriptorSetLayouts{scratchArena};
    u32 pushConstantByteSize = 0;
    usize descriptorSetLayoutCount = 0;

    for(u32 i = 0u; i < static_cast<u32>(bindingLayouts.size()); ++i){
        auto* layout = bindingLayouts[i].get();
        if(!layout){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to create {}: binding layout {} is invalid"), operationName, i);
            return MakeUnexpected(Failure{});
        }
        if(&layout->m_context != &m_context){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to create {}: binding layout {} belongs to another device"), operationName, i);
            return MakeUnexpected(Failure{});
        }

        FOUNDATION_ASSERT(layout->m_descriptorSetLayouts.size() == (layout->getBindlessDesc() ? 1u : 0u));
        FOUNDATION_ASSERT(!layout->getBindlessDesc() || layout->getBindlessDesc()->descriptorSetIndex != Limit<u32>::s_Max);

        pushConstantByteSize = Max<u32>(pushConstantByteSize, layout->m_pushConstantByteSize);
        descriptorSetLayoutCount += layout->m_descriptorSetLayouts.size();
    }

    if(bindingLayouts.size() == 1 && descriptorSetLayoutCount == 0u){
        const BindingLayout& layout = *bindingLayouts[0];
        result.layout = layout.m_pipelineLayout;
        result.pushConstantByteSize = layout.m_pushConstantByteSize;
        return result;
    }

    if(descriptorSetLayoutCount == 0u){
        const auto pipelineLayout = VulkanDetail::CreatePipelineLayout(m_context, {}, pushConstantByteSize, operationName);
        if(!pipelineLayout)
            return MakeUnexpected(Failure{});
        result.layout = *pipelineLayout;

        result.pushConstantByteSize = pushConstantByteSize;
        result.ownsLayout = true;
        return result;
    }

    u32 maxSetIndex = 0;
    for(const auto& bindingLayout : bindingLayouts){
        const BindingLayout& layout = *bindingLayout.get();
        const usize setCount = layout.m_descriptorSetLayouts.size();
        if(setCount == 0u)
            continue;
        const BindlessLayoutDesc& bindlessDesc = *layout.getBindlessDesc();
        const u32 base = bindlessDesc.descriptorSetIndex;
        maxSetIndex = Max<u32>(maxSetIndex, base + static_cast<u32>(setCount) - 1u);
    }

    if(maxSetIndex >= m_context.physicalDeviceProperties.limits.maxBoundDescriptorSets){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to create {}: descriptor set {} exceeds maxBoundDescriptorSets {}"), operationName, maxSetIndex, m_context.physicalDeviceProperties.limits.maxBoundDescriptorSets);
        return MakeUnexpected(Failure{});
    }

    const u32 totalSets = maxSetIndex + 1u;
    descriptorSetLayouts.reserve(totalSets);
    for(u32 setIndex = 0u; setIndex < totalSets; ++setIndex)
        descriptorSetLayouts.push_back(VK_NULL_HANDLE);

    for(const auto& bindingLayout : bindingLayouts){
        const BindingLayout& layout = *bindingLayout.get();
        if(layout.m_descriptorSetLayouts.empty())
            continue;
        const BindlessLayoutDesc& bindlessDesc = *layout.getBindlessDesc();
        const u32 base = bindlessDesc.descriptorSetIndex;
        for(usize localSetIndex = 0u; localSetIndex < layout.m_descriptorSetLayouts.size(); ++localSetIndex){
            const u32 setIndex = base + static_cast<u32>(localSetIndex);
            if(descriptorSetLayouts[setIndex] != VK_NULL_HANDLE){
                NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to create {}: two binding layouts map to descriptor set {}"), operationName, setIndex);
                return MakeUnexpected(Failure{});
            }
            descriptorSetLayouts[setIndex] = layout.m_descriptorSetLayouts[localSetIndex];
        }
    }

    for(u32 setIndex = 0u; setIndex < totalSets; ++setIndex){
        if(descriptorSetLayouts[setIndex] == VK_NULL_HANDLE){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: {} descriptor layouts must be dense from set 0; set {} is missing"), operationName, setIndex);
            return MakeUnexpected(Failure{});
        }
    }

    const auto pipelineLayout = VulkanDetail::CreatePipelineLayout(m_context, descriptorSetLayouts, pushConstantByteSize, operationName);
    if(!pipelineLayout)
        return MakeUnexpected(Failure{});
    result.layout = *pipelineLayout;

    result.pushConstantByteSize = pushConstantByteSize;
    result.ownsLayout = true;
    return result;
}

Expected<PipelineBindingState> Device::buildPipelineBindings(const Span<const BindingLayoutHandle> bindingLayouts, TStringView operationName, Alloc::ScratchArena& scratchArena)const{
    PipelineBindingState bindings;

    if(!VulkanDetail::IsDescriptorBufferBackendReady(m_context)){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to create {}: required descriptor-buffer backend is unavailable."), operationName);
        return MakeUnexpected(Failure{});
    }

    const auto layout = createPipelineLayoutForBindingLayouts(bindingLayouts, operationName, scratchArena);
    if(!layout)
        return MakeUnexpected(Failure{});
    bindings.pipelineLayout = layout->layout;
    bindings.pushConstantByteSize = layout->pushConstantByteSize;
    bindings.ownsPipelineLayout = layout->ownsLayout;

    for(u32 layoutIndex = 0u; layoutIndex < static_cast<u32>(bindingLayouts.size()); ++layoutIndex){
        bindings.bindingLayoutsAtCreation.push_back(bindingLayouts[layoutIndex]);
        const BindingLayout& bindingLayout = *bindingLayouts[layoutIndex];
        const BindlessLayoutDesc* const bindlessDesc = bindingLayout.getBindlessDesc();
        bindings.bindingLayoutSetIndicesAtCreation[layoutIndex] = bindlessDesc ? bindlessDesc->descriptorSetIndex : Limit<u32>::s_Max;
    }
    return bindings;
}


b8 Device::appendPipelineShaderStage(
    const Shader& shader,
    const VkShaderStageFlagBits stage,
    const TStringView operationName,
    PipelineSpecializationInfoVector& specializationInfos,
    PipelineRequiredSubgroupSizeInfoVector& subgroupSizeInfos,
    PipelineShaderStageVector& shaderStages
)const{
    auto stageInfo = VulkanDetail::MakeVkStruct<VkPipelineShaderStageCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO);
    stageInfo.stage = stage;
    stageInfo.module = shader.m_shaderModule;
    stageInfo.pName = shader.m_entryPointName.data();

    const u32 reqWaveSize = shader.m_desc.requiredWaveSize;
    if(reqWaveSize != 0u){
        const b8 isPow2 = (reqWaveSize & (reqWaveSize - 1u)) == 0u;
        const u32 minSize = m_context.subgroupSizeControlProperties.minSubgroupSize;
        const u32 maxSize = m_context.subgroupSizeControlProperties.maxSubgroupSize;
        if(!m_context.subgroupSizeControlFeatureEnabled
            || !isPow2
            || reqWaveSize < minSize
            || reqWaveSize > maxSize
            || (m_context.subgroupSizeControlProperties.requiredSubgroupSizeStages & static_cast<VkShaderStageFlags>(stage)) == 0u){
            NWB_LOGGER_ERROR(
                FOUNDATION_TEXT("Vulkan: Failed to create {}: shader '{}' requests unsupported requiredWaveSize={} (controlEnabled={}, range=[{}, {}], stageMask={:#x}).")
                , operationName
                , ConvertString(shader.m_desc.entryName)
                , reqWaveSize
                , m_context.subgroupSizeControlFeatureEnabled ? 1u : 0u
                , minSize
                , maxSize
                , static_cast<u32>(m_context.subgroupSizeControlProperties.requiredSubgroupSizeStages)
            );
            return false;
        }
        auto subgroupInfo = VulkanDetail::MakeVkStruct<VkPipelineShaderStageRequiredSubgroupSizeCreateInfo>(
            VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_REQUIRED_SUBGROUP_SIZE_CREATE_INFO
        );
        subgroupInfo.requiredSubgroupSize = reqWaveSize;
        subgroupSizeInfos.push_back(subgroupInfo);
        stageInfo.pNext = &subgroupSizeInfos.back();
    }

    if(!shader.m_specializationEntries.empty()){
        specializationInfos.push_back(shader.makeSpecializationInfo());
        stageInfo.pSpecializationInfo = &specializationInfos.back();
    }

    shaderStages.push_back(stageInfo);
    return true;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

