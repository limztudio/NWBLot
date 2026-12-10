// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "backend.h"
#include "arena_names.h"

#include <core/common/log.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_compute{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


static constexpr TStringView s_NoComputePipelineBoundReason = FOUNDATION_TEXT("no compute pipeline is bound");


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


ComputePipeline::ComputePipeline(const VulkanContext& context)noexcept
    : RefCounter<GraphicsResource>(context.cpuScheduler)
    , m_context(context)
{}

ComputePipeline::~ComputePipeline()noexcept{
    VulkanDetail::DestroyPipelineResource(m_context, *this, m_pipeline);
}

Object ComputePipeline::getNativeHandle(ObjectType objectType)noexcept{
    return VulkanDetail::GetPipelineNativeHandle(m_pipeline, objectType);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


Expected<ComputePipelineHandle> Device::createComputePipeline(const ComputePipelineDesc& desc){
    constexpr TStringView s_OperationName = FOUNDATION_TEXT("compute pipeline");
    if(!desc.computeShader){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to create compute pipeline: compute shader is null"));
        return MakeUnexpected(Failure{});
    }

    auto& cs = *MakeNotNull(desc.computeShader.get());
    if(&cs.m_context != &m_context){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to create compute pipeline: compute shader belongs to another device"));
        return MakeUnexpected(Failure{});
    }
    if(cs.m_shaderModule == VK_NULL_HANDLE || cs.m_desc.shaderType != ShaderType::Compute){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to create compute pipeline: compute shader has an invalid module or stage"));
        return MakeUnexpected(Failure{});
    }

    Alloc::ScratchArena scratchArena(VulkanArenaScope::s_ComputePipelineArena);

    ComputePipelineHandle pso(NewArenaObject<ComputePipeline>(m_context.objectArena, m_context), ComputePipelineHandle::deleter_type(&m_context.objectArena), s_AdoptRef);
    if(!pso)
        return MakeUnexpected(Failure{});
    pso->m_desc = desc;

    PipelineShaderStageVector shaderStages{ scratchArena };
    PipelineSpecializationInfoVector specInfos{ scratchArena };
    PipelineRequiredSubgroupSizeInfoVector subgroupSizeInfos{ scratchArena };
    shaderStages.reserve(1u);
    specInfos.reserve(1u);
    subgroupSizeInfos.reserve(1u);

    if(!appendPipelineShaderStage(cs, VK_SHADER_STAGE_COMPUTE_BIT, specInfos, subgroupSizeInfos, shaderStages, s_OperationName))
        return MakeUnexpected(Failure{});

    if(!configurePipelineBindings(desc.bindingLayouts, s_OperationName, scratchArena, *pso))
        return MakeUnexpected(Failure{});

    auto pipelineInfo = VulkanDetail::MakeVkStruct<VkComputePipelineCreateInfo>(VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO);
    pipelineInfo.stage = shaderStages[0];
    VulkanDetail::AttachPipelineBindingState(pipelineInfo, *pso);

    if(!createPipeline(s_OperationName, pipelineInfo, *pso))
        return MakeUnexpected(Failure{});

    return pso;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


void CommandList::setComputeState(const ComputeState& state){
    if(!recordAndValidateCommandCapability(GpuQueueCapability::Compute, VulkanArenaScope::s_SetComputeStateCommandLabel))
        return;
    if(!state.pipeline){
        rejectCommandRecording(VulkanArenaScope::s_SetComputeStateCommandLabel, FOUNDATION_TEXT("compute pipeline is null"));
        return;
    }
    if(&state.pipeline->m_context != &m_context){
        rejectCommandRecording(VulkanArenaScope::s_SetComputeStateCommandLabel, FOUNDATION_TEXT("compute pipeline belongs to another device"));
        return;
    }
    if(state.pipeline->m_pipeline == VK_NULL_HANDLE || state.pipeline->pipelineLayout == VK_NULL_HANDLE){
        rejectCommandRecording(VulkanArenaScope::s_SetComputeStateCommandLabel, FOUNDATION_TEXT("compute pipeline has no valid native pipeline or layout"));
        return;
    }
    if(state.indirectParams && (state.indirectParams->m_buffer == VK_NULL_HANDLE || !state.indirectParams->m_creationDesc.isDrawIndirectArgs)){
        rejectCommandRecording(VulkanArenaScope::s_SetComputeStateCommandLabel, FOUNDATION_TEXT("indirect buffer has no valid native buffer or indirect-argument usage"));
        return;
    }
    if(state.indirectParams && !validateBufferForGpuStateValidated(state.indirectParams, ResourceStates::IndirectArgument, VulkanArenaScope::s_SetComputeStateCommandLabel, VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT))
        return;

    endActiveRenderPass();
    if(!m_pendingImageBarriers.empty() || !m_pendingBufferBarriers.empty()){
        commitBarriers();
        if(m_commandRecordingFailed)
            return;
    }

    const b8 bindPipeline = !m_hasBoundComputeState || m_currentComputeState.pipeline != state.pipeline;
    clearDirtyPipelineStates(s_DirtyComputeState);
    invalidateGraphicsDrawValidationCache();
    m_currentComputeState = state;
    m_dirtyPipelineStateMask |= s_DirtyComputeState;
    m_hasBoundComputeState = true;
    retainResource(state.indirectParams);

    auto& pipeline = *MakeNotNull(state.pipeline);
    updateActivePushConstantPipeline(s_PipelineKindCompute, pipeline.pipelineLayout, pipeline.pushConstantByteSize, GpuQueueCapability::Compute);
    retainResource(&pipeline);
    if(bindPipeline)
        m_context.deviceDispatch.vkCmdBindPipeline(m_currentCmdBuf->m_cmdBuf, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline.m_pipeline);
}

void CommandList::dispatch(u32 groupsX, u32 groupsY, u32 groupsZ){
    constexpr TStringView s_OperationName = FOUNDATION_TEXT("dispatch");
    if(groupsX == 0 || groupsY == 0 || groupsZ == 0)
        return;
    if(!recordAndValidateCommandCapability(GpuQueueCapability::Compute, s_OperationName))
        return;
    if(!m_currentComputeState.pipeline){
        rejectCommandRecording(s_OperationName, __hidden_compute::s_NoComputePipelineBoundReason);
        return;
    }

    const auto& limits = m_context.physicalDeviceProperties.limits;
    if(!VulkanDetail::AreDispatchGroupCountsValid(groupsX, groupsY, groupsZ, { limits.maxComputeWorkGroupCount[0u], limits.maxComputeWorkGroupCount[1u], limits.maxComputeWorkGroupCount[2u] })){
        rejectCommandRecording(s_OperationName, FOUNDATION_TEXT("group counts exceed device limits"));
        return;
    }

    m_context.deviceDispatch.vkCmdDispatch(m_currentCmdBuf->m_cmdBuf, groupsX, groupsY, groupsZ);
}

b8 CommandList::transitionAndCommitIndirectArgumentBuffer(Buffer& buffer, const u64 offsetBytes, const u64 sizeBytes){
    const BufferRange indirectRange(offsetBytes, sizeBytes);
    const ResourceStates::Mask currentState = m_stateTracker.getBufferState(&buffer, indirectRange);
    const ResourceStates::Mask targetState = (
        currentState != ResourceStates::Unknown
        && !VulkanDetail::HasBufferDeviceWriteState(currentState)
        && (currentState & (ResourceStates::ShaderResource | ResourceStates::ConstantBuffer)) != ResourceStates::Unknown
    )
        ? (currentState | ResourceStates::IndirectArgument)
        : ResourceStates::IndirectArgument;

    setBufferState(&buffer, targetState, false, indirectRange);
    if(m_commandRecordingFailed)
        return false;
    commitBarriers();
    return !m_commandRecordingFailed;
}

void CommandList::dispatchIndirect(u32 offsetBytes){
    if(!recordAndValidateCommandCapability(GpuQueueCapability::Compute, VulkanArenaScope::s_DispatchIndirectCommandLabel))
        return;
    if(!m_currentComputeState.pipeline){
        rejectCommandRecording(VulkanArenaScope::s_DispatchIndirectCommandLabel, __hidden_compute::s_NoComputePipelineBoundReason);
        return;
    }
    if(!m_currentComputeState.indirectParams){
        rejectCommandRecording(VulkanArenaScope::s_DispatchIndirectCommandLabel, FOUNDATION_TEXT("no indirect buffer is bound"));
        return;
    }

    auto& buffer = *MakeNotNull(m_currentComputeState.indirectParams);
    if((offsetBytes & s_BufferAlignmentMask) != 0u){
        rejectCommandRecording(VulkanArenaScope::s_DispatchIndirectCommandLabel, FOUNDATION_TEXT("indirect argument offset is not 4-byte aligned"));
        return;
    }
    if(!VulkanDetail::IsBufferRangeInBounds(buffer.m_creationDesc, offsetBytes, sizeof(DispatchIndirectArguments))){
        rejectCommandRecording(VulkanArenaScope::s_DispatchIndirectCommandLabel, FOUNDATION_TEXT("indirect argument range is outside the buffer"));
        return;
    }

    if(!transitionAndCommitIndirectArgumentBuffer(buffer, offsetBytes, sizeof(DispatchIndirectArguments)))
        return;

    m_context.deviceDispatch.vkCmdDispatchIndirect(m_currentCmdBuf->m_cmdBuf, buffer.m_buffer, offsetBytes);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

