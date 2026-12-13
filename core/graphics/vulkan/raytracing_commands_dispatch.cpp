// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "raytracing_internal.h"

#include <core/common/log.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace VulkanDetail{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 ValidateRayDispatchDimensions(const RayTracingDispatchRaysArguments& arguments, const RayDispatchLimits& limits)noexcept{
    if(arguments.width == 0u || arguments.height == 0u || arguments.depth == 0u)
        return true;
    if(limits.maxInvocationCount == 0u)
        return false;

    const u64 widthHeight = static_cast<u64>(arguments.width) * static_cast<u64>(arguments.height);
    if(widthHeight > Limit<u64>::s_Max / static_cast<u64>(arguments.depth))
        return false;
    if(widthHeight * static_cast<u64>(arguments.depth) > limits.maxInvocationCount)
        return false;

    const Array<u32, 3u> dimensions = { arguments.width, arguments.height, arguments.depth };
    for(u32 axis = 0u; axis < dimensions.size(); ++axis){
        const u64 maxAxisCount = limits.maxAxisCounts[axis];
        const u64 maxAxisSize = limits.maxAxisSizes[axis];
        if(maxAxisCount == 0u || maxAxisSize == 0u)
            return false;
        if(static_cast<u64>(dimensions[axis]) > maxAxisCount * maxAxisSize)
            return false;
    }
    return true;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


void CommandList::setRayTracingState(const RayTracingState& state){
    constexpr TStringView s_SetRayTracingStateOperation = FOUNDATION_TEXT("set ray-tracing state");
    if(!recordAndValidateCommandCapability(GpuQueueCapability::Compute, s_SetRayTracingStateOperation))
        return;

    ShaderTable* const shaderTable = state.shaderTable;
    RayTracingPipeline* const pipeline = shaderTable ? shaderTable->m_pipeline.get() : nullptr;
    FOUNDATION_ASSERT(!shaderTable || (pipeline && &pipeline->m_context == &shaderTable->m_context && &pipeline->m_device == &shaderTable->m_device));
    if(
        shaderTable
        && (
            &shaderTable->m_context != &m_context
            || &shaderTable->m_device != &m_device
            || pipeline->m_pipeline == VK_NULL_HANDLE
            || pipeline->pipelineLayout == VK_NULL_HANDLE
            || !m_context.extensions.khrRayTracingPipeline
            || !m_context.rayTracingPipelineFeatureEnabled
            || !m_context.deviceDispatch.vkCmdTraceRaysKHR
        )
    ){
        rejectCommandRecording(s_SetRayTracingStateOperation, FOUNDATION_TEXT("shader table or retained pipeline is foreign, unavailable, or not ready"));
        return;
    }
    if(state.indirectParams && (state.indirectParams->m_buffer == VK_NULL_HANDLE || !state.indirectParams->m_creationDesc.isDrawIndirectArgs)){
        rejectCommandRecording(s_SetRayTracingStateOperation, FOUNDATION_TEXT("indirect buffer has no valid native buffer or indirect-argument usage"));
        return;
    }
    if(state.indirectParams && !validateBufferForGpuStateValidated(state.indirectParams, ResourceStates::IndirectArgument, s_SetRayTracingStateOperation, VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT))
        return;

    endActiveRenderPass();
    if(!m_pendingImageBarriers.empty() || !m_pendingBufferBarriers.empty()){
        commitBarriers();
        if(m_commandRecordingFailed)
            return;
    }
    clearDirtyPipelineStates(s_DirtyRayTracingState);
    invalidateGraphicsDrawValidationCache();
    m_currentRayTracingState = state;
    m_dirtyPipelineStateMask |= s_DirtyRayTracingState;
    retainResource(state.indirectParams);

    if(!shaderTable){
        updateActivePushConstantPipeline(VK_NULL_HANDLE, 0u, GpuQueueCapability::None);
        return;
    }

    updateActivePushConstantPipeline(pipeline->pipelineLayout, pipeline->pushConstantByteSize, GpuQueueCapability::Compute);
    retainResource(shaderTable);

    m_context.deviceDispatch.vkCmdBindPipeline(m_currentCmdBuf->m_cmdBuf, VK_PIPELINE_BIND_POINT_RAY_TRACING_KHR, pipeline->m_pipeline);
}


b8 CommandList::resolveShaderTableRegions(
    const TStringView operation,
    ShaderTable& shaderTable,
    VkStridedDeviceAddressRegionKHR& outRaygen,
    VkStridedDeviceAddressRegionKHR& outMiss,
    VkStridedDeviceAddressRegionKHR& outHit,
    VkStridedDeviceAddressRegionKHR& outCallable
){
    if(&shaderTable.m_context != &m_context || &shaderTable.m_device != &m_device){
        rejectCommandRecording(operation, FOUNDATION_TEXT("shader table belongs to another device generation"));
        return false;
    }

    const auto snapshot = shaderTable.captureDispatchSnapshot();
    auto& pipeline = *MakeNotNull(snapshot.pipeline.get());
    FOUNDATION_ASSERT(&pipeline.m_context == &m_context && &pipeline.m_device == &m_device);
    if(pipeline.m_pipeline == VK_NULL_HANDLE || pipeline.pipelineLayout == VK_NULL_HANDLE){
        rejectCommandRecording(operation, FOUNDATION_TEXT("shader table pipeline is not ready"));
        return false;
    }

    const auto handleLayout = VulkanDetail::ComputeRayTracingHandleLayout(m_context, operation);
    if(!handleLayout){
        rejectCommandRecording(operation, FOUNDATION_TEXT("shader group handle layout is invalid"));
        return false;
    }
    const u32 handleSizeAligned = handleLayout->handleSizeAligned;
    const u32 handleAlignment = handleLayout->handleAlignment;
    const u32 baseAlignment = handleLayout->baseAlignment;
    const u32 maxShaderGroupStride = m_context.rayTracingPipelineProperties.maxShaderGroupStride;
    if(maxShaderGroupStride == 0u || handleSizeAligned > maxShaderGroupStride){
        rejectCommandRecording(operation, FOUNDATION_TEXT("shader table stride is invalid"));
        return false;
    }

    const auto buildRegion = [&](const ShaderTable::DispatchRegionSnapshot& regionSnapshot, const b8 required)noexcept -> Expected<VkStridedDeviceAddressRegionKHR>{
        Buffer* const buffer = regionSnapshot.buffer.get();
        if(!buffer){
            if(required || regionSnapshot.offset != 0u || regionSnapshot.recordCount != 0u || regionSnapshot.recordStride != 0u || regionSnapshot.selectedGroupCount != 0u)
                return MakeUnexpected(Failure{});
            return VkStridedDeviceAddressRegionKHR{};
        }
        if(
            regionSnapshot.recordCount == 0u
            || regionSnapshot.recordStride < handleSizeAligned
            || regionSnapshot.recordStride > maxShaderGroupStride
            || (regionSnapshot.recordStride % handleAlignment) != 0u
            || regionSnapshot.selectedGroupCount != static_cast<usize>(regionSnapshot.recordCount)
            || (required && regionSnapshot.recordCount != 1u)
            || &buffer->m_context != &m_context
            || buffer->getDeviceGeneration() != m_context.deviceGeneration
            || !isBufferReadyForCommandQueue(buffer, VK_BUFFER_USAGE_SHADER_BINDING_TABLE_BIT_KHR | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT)
            || buffer->m_buffer == VK_NULL_HANDLE
            || buffer->m_deviceAddress == 0u
        )
            return MakeUnexpected(Failure{});

        const BufferDesc& creationDesc = buffer->getCreationDescription();
        constexpr u8 s_RequiredQueueSharing = static_cast<u8>(ResourceQueueSharing::GraphicsAndAsyncCompute);
        if(
            !creationDesc.isShaderBindingTable
            || creationDesc.cpuAccess != CpuAccessMode::Write
            || (static_cast<u8>(creationDesc.queueSharing) & s_RequiredQueueSharing) != s_RequiredQueueSharing
            || (buffer->m_bufferInfo.usage & VK_BUFFER_USAGE_SHADER_BINDING_TABLE_BIT_KHR) == 0u
            || (buffer->m_bufferInfo.usage & VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT) == 0u
        )
            return MakeUnexpected(Failure{});

        const u64 regionSize = static_cast<u64>(regionSnapshot.recordCount) * regionSnapshot.recordStride;
        if(!VulkanDetail::IsBufferRangeInBounds(creationDesc, regionSnapshot.offset, regionSize) || regionSnapshot.offset > Limit<u64>::s_Max - buffer->m_deviceAddress)
            return MakeUnexpected(Failure{});

        const u64 deviceAddress = buffer->m_deviceAddress + regionSnapshot.offset;
        if(deviceAddress % baseAlignment != 0u || regionSize > Limit<u64>::s_Max - deviceAddress)
            return MakeUnexpected(Failure{});

        return VkStridedDeviceAddressRegionKHR{ deviceAddress, regionSnapshot.recordStride, regionSize };
    };

    const auto raygenRegion = buildRegion(snapshot.rayGeneration, true);
    const auto missRegion = buildRegion(snapshot.miss, false);
    const auto hitRegion = buildRegion(snapshot.hit, false);
    const auto callableRegion = buildRegion(snapshot.callable, false);
    if(!raygenRegion || !missRegion || !hitRegion || !callableRegion){
        rejectCommandRecording(operation, FOUNDATION_TEXT("shader table regions are incoherent or not ready"));
        return false;
    }

    retainResource(snapshot.rayGeneration.buffer.get());
    retainResource(snapshot.miss.buffer.get());
    retainResource(snapshot.hit.buffer.get());
    retainResource(snapshot.callable.buffer.get());

    outRaygen = *raygenRegion;
    outMiss = *missRegion;
    outHit = *hitRegion;
    outCallable = *callableRegion;
    return true;
}


void CommandList::dispatchRays(const RayTracingDispatchRaysArguments& args){
    if(args.width == 0u || args.height == 0u || args.depth == 0u)
        return;

    if(!recordAndValidateCommandCapability(GpuQueueCapability::Compute, s_DispatchRaysOperation))
        return;

    if(
        m_context.device == VK_NULL_HANDLE
        || m_context.deviceGeneration == 0u
        || m_device.getDeviceGeneration() != m_context.deviceGeneration
        || !m_context.extensions.khrRayTracingPipeline
        || !m_context.extensions.bufferDeviceAddress
        || !m_context.rayTracingPipelineFeatureEnabled
        || !m_context.deviceDispatch.vkCmdTraceRaysKHR
    ){
        rejectCommandRecording(s_DispatchRaysOperation, FOUNDATION_TEXT("ray-tracing dispatch is unavailable on this device generation"));
        return;
    }

    ShaderTable* const shaderTable = m_currentRayTracingState.shaderTable;
    if(!shaderTable){
        rejectCommandRecording(s_DispatchRaysOperation, FOUNDATION_TEXT("no shader table is bound"));
        return;
    }

    VulkanDetail::RayDispatchLimits dispatchLimits;
    dispatchLimits.maxInvocationCount = m_context.rayTracingPipelineProperties.maxRayDispatchInvocationCount;
    for(u32 axis = 0u; axis < dispatchLimits.maxAxisCounts.size(); ++axis){
        dispatchLimits.maxAxisCounts[axis] = m_context.physicalDeviceProperties.limits.maxComputeWorkGroupCount[axis];
        dispatchLimits.maxAxisSizes[axis] = m_context.physicalDeviceProperties.limits.maxComputeWorkGroupSize[axis];
    }
    if(!VulkanDetail::ValidateRayDispatchDimensions(args, dispatchLimits)){
        rejectCommandRecording(s_DispatchRaysOperation, FOUNDATION_TEXT("dispatch dimensions exceed device limits"));
        return;
    }

    VkStridedDeviceAddressRegionKHR raygenRegion{};
    VkStridedDeviceAddressRegionKHR missRegion{};
    VkStridedDeviceAddressRegionKHR hitRegion{};
    VkStridedDeviceAddressRegionKHR callableRegion{};
    if(!resolveShaderTableRegions(s_DispatchRaysOperation, *shaderTable, raygenRegion, missRegion, hitRegion, callableRegion))
        return;

    m_context.deviceDispatch.vkCmdTraceRaysKHR(m_currentCmdBuf->m_cmdBuf, &raygenRegion, &missRegion, &hitRegion, &callableRegion, args.width, args.height, args.depth);
}


void CommandList::dispatchRaysIndirect(const u32 offsetBytes){
    if(!recordAndValidateCommandCapability(GpuQueueCapability::Compute, s_DispatchRaysIndirectOperation))
        return;

    if(
        m_context.device == VK_NULL_HANDLE
        || m_context.deviceGeneration == 0u
        || m_device.getDeviceGeneration() != m_context.deviceGeneration
        || !m_context.extensions.khrRayTracingPipeline
        || !m_context.extensions.bufferDeviceAddress
        || !m_context.rayTracingPipelineFeatureEnabled
        || !m_context.rayTracingPipelineTraceRaysIndirectFeatureEnabled
        || !m_context.deviceDispatch.vkCmdTraceRaysIndirectKHR
    ){
        rejectCommandRecording(s_DispatchRaysIndirectOperation, FOUNDATION_TEXT("indirect ray-tracing dispatch is unavailable on this device generation"));
        return;
    }

    ShaderTable* const shaderTable = m_currentRayTracingState.shaderTable;
    if(!shaderTable){
        rejectCommandRecording(s_DispatchRaysIndirectOperation, FOUNDATION_TEXT("no shader table is bound"));
        return;
    }
    if(!m_currentRayTracingState.indirectParams){
        rejectCommandRecording(s_DispatchRaysIndirectOperation, FOUNDATION_TEXT("no indirect buffer is bound"));
        return;
    }

    auto& buffer = *MakeNotNull(m_currentRayTracingState.indirectParams);
    if((offsetBytes & s_BufferAlignmentMask) != 0u){
        rejectCommandRecording(s_DispatchRaysIndirectOperation, FOUNDATION_TEXT("indirect argument offset is not 4-byte aligned"));
        return;
    }
    if(!VulkanDetail::IsBufferRangeInBounds(buffer.m_creationDesc, offsetBytes, sizeof(VkTraceRaysIndirectCommandKHR))){
        rejectCommandRecording(s_DispatchRaysIndirectOperation, FOUNDATION_TEXT("indirect argument range is outside the buffer"));
        return;
    }
    if(
        &buffer.m_context != &m_context
        || buffer.getDeviceGeneration() != m_context.deviceGeneration
        || buffer.m_buffer == VK_NULL_HANDLE
        || (buffer.m_bufferInfo.usage & VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT) == 0u
        || (buffer.m_bufferInfo.usage & VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT) == 0u
        || buffer.m_deviceAddress == 0u
        || static_cast<u64>(offsetBytes) > Limit<u64>::s_Max - buffer.m_deviceAddress
    ){
        rejectCommandRecording(s_DispatchRaysIndirectOperation, FOUNDATION_TEXT("indirect argument buffer lacks device address or indirect-argument usage"));
        return;
    }

    if(!transitionAndCommitIndirectArgumentBuffer(buffer, offsetBytes, sizeof(VkTraceRaysIndirectCommandKHR)))
        return;

    retainResource(&buffer);

    VkStridedDeviceAddressRegionKHR raygenRegion{};
    VkStridedDeviceAddressRegionKHR missRegion{};
    VkStridedDeviceAddressRegionKHR hitRegion{};
    VkStridedDeviceAddressRegionKHR callableRegion{};
    if(!resolveShaderTableRegions(s_DispatchRaysIndirectOperation, *shaderTable, raygenRegion, missRegion, hitRegion, callableRegion))
        return;

    m_context.deviceDispatch.vkCmdTraceRaysIndirectKHR(
        m_currentCmdBuf->m_cmdBuf,
        &raygenRegion,
        &missRegion,
        &hitRegion,
        &callableRegion,
        buffer.m_deviceAddress + static_cast<u64>(offsetBytes)
    );
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

