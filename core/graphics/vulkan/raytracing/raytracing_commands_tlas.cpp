// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "raytracing_internal.h"

#include <core/graphics/vulkan/arena_names.h>
#include <core/common/log.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


void CommandList::buildTopLevelAccelStruct(RayTracingAccelStruct* accelStructResource, const RayTracingInstanceDesc* instances, usize numInstances, RayTracingAccelStructBuildFlags::Mask buildFlags){
    constexpr TStringView s_BuildTlasOperation = FOUNDATION_TEXT("build TLAS");
    VkBuildAccelerationStructureFlagsKHR vkBuildFlags = 0u;
    if(!validateTopLevelAccelStructBuildPrefix(instances, FOUNDATION_TEXT("instance data is null"), numInstances, buildFlags, FOUNDATION_TEXT("build top-level acceleration structure"), s_BuildTlasOperation, accelStructResource, vkBuildFlags))
        return;

    auto& as = *MakeNotNull(accelStructResource);
    const TlasBuildReferences buildReferences{ .instances = Span<const RayTracingInstanceDesc>(instances, numInstances) };
    if(!validateTopLevelAccelStructReferences(buildReferences, buildFlags))
        return;

    const auto instanceDataSizeResult = TryMultiply<u64>(static_cast<u64>(numInstances), sizeof(VkAccelerationStructureInstanceKHR));
    if(!instanceDataSizeResult){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to build TLAS: instance buffer size overflows"));
        return;
    }
    const u64 instanceDataSize = *instanceDataSizeResult;
    const auto instanceInput = suballocateBuildInput(instanceDataSize, s_TlasInstanceDataAlignment, FOUNDATION_TEXT("allocate TLAS instance input"));
    if(!instanceInput)
        return;
    const VkDeviceAddress instanceDataAddress = VulkanDetail::GetBufferDeviceAddress(instanceInput->buffer.get(), instanceInput->offset);
    const auto mappedInstanceData = MakeNotNull(static_cast<u8*>(instanceInput->cpuAddress));

    auto buildVkInstance = [&](usize i)noexcept{
        const RayTracingPackedInstance packed = PackTopLevelAccelStructInstance(instances[i], instances[i].bottomLevelAS);
        const u64 destinationOffset = static_cast<u64>(i) * sizeof(RayTracingPackedInstance);
        FOUNDATION_MEMCPY(mappedInstanceData.get() + static_cast<usize>(destinationOffset), sizeof(RayTracingPackedInstance), &packed, sizeof(RayTracingPackedInstance));
    };

    if(taskScheduler().isParallelEnabled() && numInstances >= s_ParallelTlasInstanceThreshold){
        const auto parallelWork = taskScheduler().parallelFor(static_cast<usize>(0), numInstances, s_TlasInstanceGrainSize, buildVkInstance);
        if(!parallelWork){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: acceleration-structure preparation rejected CPU work: {}"), static_cast<u32>(parallelWork.error()));
            m_commandRecordingFailed = true;
            m_recordingFastCapabilityMask = 0u;
            return;
        }
    }
    else{
        for(usize i = 0u; i < numInstances; ++i)
            buildVkInstance(i);
    }

    if(!buildTopLevelAccelStructFromInstanceData(as, instanceDataAddress, numInstances, buildFlags, vkBuildFlags, s_BuildTlasOperation, buildReferences))
        return;
}

void CommandList::buildTopLevelAccelStructFromBuffer(
    RayTracingAccelStruct* accelStructResource,
    Buffer* instanceBuffer,
    u64 instanceBufferOffset,
    usize numInstances,
    const Span<const RayTracingAccelStructHandle> referencedBlases,
    RayTracingAccelStructBuildFlags::Mask buildFlags
){
    constexpr TStringView s_BuildTlasFromBufferOperation = FOUNDATION_TEXT("build TLAS from buffer");
    VkBuildAccelerationStructureFlagsKHR vkBuildFlags = 0u;
    if(!validateTopLevelAccelStructBuildPrefix(
        instanceBuffer,
        FOUNDATION_TEXT("instance buffer is null"),
        numInstances,
        buildFlags,
        FOUNDATION_TEXT("build top-level acceleration structure from buffer"),
        s_BuildTlasFromBufferOperation,
        accelStructResource,
        vkBuildFlags
    ))
        return;

    auto& as = *MakeNotNull(accelStructResource);

    const TlasBuildReferences buildReferences{ .blases = referencedBlases };
    if(!validateTopLevelAccelStructReferences(buildReferences, buildFlags))
        return;
    auto& instanceBufferImpl = *MakeNotNull(instanceBuffer);
    if(!isBufferReadyForCommandQueue(&instanceBufferImpl, VulkanDetail::s_AccelStructBuildInputUsage)){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to build TLAS from buffer: instance buffer is foreign or not ready"));
        return;
    }
    const BufferDesc& instanceBufferCreationDesc = instanceBufferImpl.getCreationDescription();
    if(!instanceBufferCreationDesc.isAccelStructBuildInput){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to build TLAS from buffer: instance buffer was not created with acceleration-structure build input usage"));
        return;
    }

    const u64 instanceDataBytes = static_cast<u64>(numInstances) * sizeof(VkAccelerationStructureInstanceKHR);
    if(!VulkanDetail::IsBufferRangeInBounds(instanceBufferCreationDesc, instanceBufferOffset, instanceDataBytes)){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to build TLAS from buffer: instance buffer range is outside the buffer"));
        return;
    }

    ensureReadOnlyBufferState(instanceBufferImpl, ResourceStates::AccelStructBuildInput, BufferRange(instanceBufferOffset, instanceDataBytes));
    if(m_commandRecordingFailed)
        return;

    const VkDeviceAddress instanceDataAddress = VulkanDetail::GetBufferDeviceAddress(instanceBuffer, instanceBufferOffset);
    if(!buildTopLevelAccelStructFromInstanceData(as, instanceDataAddress, numInstances, buildFlags, vkBuildFlags, s_BuildTlasFromBufferOperation, buildReferences))
        return;

    retainResource(instanceBuffer);
}

b8 CommandList::validateTopLevelAccelStructBuildPrefix(
    const void* const instanceSource,
    const TStringView nullSourceReason,
    const usize numInstances,
    const RayTracingAccelStructBuildFlags::Mask buildFlags,
    const TStringView capabilityOperation,
    const TStringView operationName,
    RayTracingAccelStruct* const accelStructResource,
    VkBuildAccelerationStructureFlagsKHR& outVkBuildFlags
){
    outVkBuildFlags = 0u;
    if(!recordAndValidateCommandCapability(GpuQueueCapability::Compute, capabilityOperation))
        return false;
    if(!accelStructResource){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to {}: acceleration structure is null"), operationName);
        return false;
    }
    if(!instanceSource && numInstances > 0u){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to {}: {}"), operationName, nullSourceReason);
        return false;
    }
    if(numInstances == 0u)
        return false;
    if(numInstances > UINT32_MAX){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to {}: instance count exceeds Vulkan limit"), operationName);
        return false;
    }

    if(!m_context.extensions.khrAccelerationStructure || !m_context.accelerationStructureFeatureEnabled)
        return false;

    auto& as = *MakeNotNull(accelStructResource);
    if(!as.m_isTopLevelAtCreation){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to {}: acceleration structure is not top-level"), operationName);
        return false;
    }
    const auto vkBuildFlagsResult = VulkanDetail::ConvertAccelStructBuildFlags(buildFlags, operationName);
    if(!vkBuildFlagsResult)
        return false;
    outVkBuildFlags = *vkBuildFlagsResult;
    return true;
}

b8 CommandList::validateTopLevelAccelStructReferences(const TlasBuildReferences& buildReferences, const RayTracingAccelStructBuildFlags::Mask buildFlags){
    const b8 allowEmptyInstances = (buildFlags & RayTracingAccelStructBuildFlags::AllowEmptyInstances) != 0u;
    constexpr usize s_ValidatedBlasCacheCapacity = 8u;
    Array<const AccelStruct*, s_ValidatedBlasCacheCapacity> validatedBlasCache{};
    usize validatedBlasCacheCount = 0u;
    usize validatedBlasCacheNext = 0u;
    for(usize i = 0u; i < buildReferences.size(); ++i){
        AccelStruct* const blas = buildReferences[i];
        if(!blas){
            if(allowEmptyInstances && !buildReferences.instances.empty())
                continue;

            NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to build TLAS: bottom-level acceleration structure {} is null"), i);
            return false;
        }
        b8 blasValidated = false;
        for(usize cacheIndex = 0u; cacheIndex < validatedBlasCacheCount; ++cacheIndex){
            if(validatedBlasCache[cacheIndex] == blas){
                blasValidated = true;
                break;
            }
        }
        if(!blasValidated){
            Buffer* const backingBuffer = blas->getBackingBuffer();
            if(blas->m_isTopLevelAtCreation || !m_device.isAccelStructReadyForGpuUse(blas) || !backingBuffer || !isBufferAdmittedToCommandQueue(*backingBuffer)){
                NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to build TLAS: bottom-level acceleration structure {} is invalid"), i);
                return false;
            }
            validatedBlasCache[validatedBlasCacheNext] = blas;
            validatedBlasCacheNext = (validatedBlasCacheNext + 1u) % s_ValidatedBlasCacheCapacity;
            if(validatedBlasCacheCount < s_ValidatedBlasCacheCapacity)
                ++validatedBlasCacheCount;
        }
        if(!allowEmptyInstances && !buildReferences.instances.empty() && buildReferences.instances[i].instanceMask == 0u){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to build TLAS: instance {} has a zero mask"), i);
            return false;
        }
    }
    return true;
}

b8 CommandList::buildTopLevelAccelStructFromInstanceData(
    RayTracingAccelStruct& as,
    const VkDeviceAddress instanceDataAddress,
    const usize numInstances,
    const RayTracingAccelStructBuildFlags::Mask buildFlags,
    const VkBuildAccelerationStructureFlagsKHR vkBuildFlags,
    TStringView operationName,
    const TlasBuildReferences& buildReferences
){
    Buffer* const backingBuffer = as.getBackingBuffer();
    if(!m_device.isAccelStructReadyForGpuUse(&as) || !backingBuffer || !isBufferAdmittedToCommandQueue(*backingBuffer)){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to {}: acceleration structure storage is not ready"), operationName);
        return false;
    }
    if(instanceDataAddress == 0u || instanceDataAddress % s_TlasInstanceDataAlignment != 0u){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to {}: instance data device address must be 16-byte aligned"), operationName);
        return false;
    }

    const b8 performUpdate = (buildFlags & RayTracingAccelStructBuildFlags::PerformUpdate) != 0u;
    if(performUpdate && !(buildFlags & RayTracingAccelStructBuildFlags::AllowUpdate)){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to {}: PerformUpdate requires AllowUpdate"), operationName);
        return false;
    }
    if(performUpdate && !(as.m_desc.buildFlags & RayTracingAccelStructBuildFlags::AllowUpdate)){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to {}: acceleration structure creation did not allow updates"), operationName);
        return false;
    }

    auto geometry = VulkanDetail::MakeVkStruct<VkAccelerationStructureGeometryKHR>(VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR);
    geometry.geometryType = VK_GEOMETRY_TYPE_INSTANCES_KHR;
    geometry.geometry.instances.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR;
    geometry.geometry.instances.arrayOfPointers = VK_FALSE;
    geometry.geometry.instances.data.deviceAddress = instanceDataAddress;

    const auto primitiveCount = static_cast<u32>(numInstances);
    const AccelStructGeometryBuildSignature geometrySignature = VulkanDetail::MakeAccelStructGeometryBuildSignature(geometry, nullptr, nullptr, primitiveCount, false);
    const auto hasPriorBuildResult = validateAccelStructBuildSignature(as, VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR, vkBuildFlags, &geometrySignature, 1u, performUpdate, operationName);
    if(!hasPriorBuildResult)
        return false;

    auto buildInfo = VulkanDetail::MakeVkStruct<VkAccelerationStructureBuildGeometryInfoKHR>(VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR);
    buildInfo.type = VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR;
    buildInfo.flags = vkBuildFlags;
    buildInfo.mode = performUpdate ? VK_BUILD_ACCELERATION_STRUCTURE_MODE_UPDATE_KHR : VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
    buildInfo.srcAccelerationStructure = performUpdate ? as.m_accelStruct : VK_NULL_HANDLE;
    buildInfo.dstAccelerationStructure = as.m_accelStruct;
    buildInfo.geometryCount = 1;
    buildInfo.pGeometries = &geometry;

    auto sizeInfo = VulkanDetail::MakeVkStruct<VkAccelerationStructureBuildSizesInfoKHR>(VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR);
    m_context.deviceDispatch.vkGetAccelerationStructureBuildSizesKHR(m_context.device, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR, &buildInfo, &primitiveCount, &sizeInfo);

    auto* asBuffer = as.m_buffer.get();
    if(!asBuffer || asBuffer->getCreationDescription().byteSize < sizeInfo.accelerationStructureSize){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to {}: acceleration structure storage is too small"), operationName);
        FOUNDATION_ASSERT_MSG(false, FOUNDATION_TEXT("Vulkan: Failed to build TLAS: acceleration structure storage is too small"));
        return false;
    }

    const VkDeviceSize scratchSize = performUpdate ? sizeInfo.updateScratchSize : sizeInfo.buildScratchSize;
    const u64 scratchAlignment = Max<u64>(static_cast<u64>(m_context.accelStructProperties.minAccelerationStructureScratchOffsetAlignment), 1u);
    const auto scratchAddressResult = suballocateBuildScratchAddress(scratchSize, scratchAlignment, FOUNDATION_TEXT("allocate TLAS scratch buffer"));
    if(!scratchAddressResult)
        return false;
    buildInfo.scratchData.deviceAddress = *scratchAddressResult;

    {
        auto reuseBarrier = VulkanDetail::MakeVkStruct<VkMemoryBarrier2>(VK_STRUCTURE_TYPE_MEMORY_BARRIER_2);
        reuseBarrier.srcStageMask = VK_PIPELINE_STAGE_2_ACCELERATION_STRUCTURE_BUILD_BIT_KHR;
        reuseBarrier.srcAccessMask = VK_ACCESS_2_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
        reuseBarrier.dstStageMask = VK_PIPELINE_STAGE_2_ACCELERATION_STRUCTURE_BUILD_BIT_KHR;
        reuseBarrier.dstAccessMask = VK_ACCESS_2_ACCELERATION_STRUCTURE_WRITE_BIT_KHR | VK_ACCESS_2_ACCELERATION_STRUCTURE_READ_BIT_KHR;

        executePipelineBarrier({ &reuseBarrier, 1u }, {}, {});
    }
    if(m_commandRecordingFailed)
        return false;

    VkAccelerationStructureBuildRangeInfoKHR rangeInfo = {};
    rangeInfo.primitiveCount = primitiveCount;
    const VkAccelerationStructureBuildRangeInfoKHR* pRangeInfo = &rangeInfo;
    if(!m_currentCmdBuf->appendPendingAccelStructBuildCommit(as, VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR, vkBuildFlags, Span<const AccelStructGeometryBuildSignature>(&geometrySignature, 1u), buildReferences)){
        rejectCommandRecording(operationName, VulkanDetail::s_RetainBuildSignatureFailedReason);
        return false;
    }
    m_context.deviceDispatch.vkCmdBuildAccelerationStructuresKHR(m_currentCmdBuf->m_cmdBuf, 1, &buildInfo, &pRangeInfo);
    if(!m_stateTracker.isPermanentBuffer(*asBuffer))
        m_stateTracker.beginTrackingTransientBuffer(*asBuffer, ResourceStates::AccelStructWrite, s_EntireBuffer, false, true);
    return true;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


static_assert(sizeof(RayTracingPackedInstance) == sizeof(VkAccelerationStructureInstanceKHR), "RayTracingPackedInstance size must match VkAccelerationStructureInstanceKHR");
static_assert(alignof(RayTracingPackedInstance) >= alignof(VkAccelerationStructureInstanceKHR), "RayTracingPackedInstance alignment must satisfy VkAccelerationStructureInstanceKHR");

RayTracingPackedInstance PackTopLevelAccelStructInstance(const RayTracingInstanceDesc& desc, const RayTracingAccelStruct* const blas)noexcept{
    VkAccelerationStructureInstanceKHR vkInst = {};

    FOUNDATION_MEMCPY(&vkInst.transform, sizeof(VkTransformMatrixKHR), &desc.transform, sizeof(VkTransformMatrixKHR));

    vkInst.instanceCustomIndex = desc.instanceID & GraphicsBackend::s_InstanceFieldMask24Bit;
    vkInst.mask = desc.instanceMask;
    vkInst.instanceShaderBindingTableRecordOffset = desc.instanceContributionToHitGroupIndex & GraphicsBackend::s_InstanceFieldMask24Bit;
    vkInst.flags = 0;

    if(desc.flags & RayTracingInstanceFlags::TriangleCullDisable)
        vkInst.flags |= VK_GEOMETRY_INSTANCE_TRIANGLE_FACING_CULL_DISABLE_BIT_KHR;
    if(desc.flags & RayTracingInstanceFlags::TriangleFrontCounterclockwise)
        vkInst.flags |= VK_GEOMETRY_INSTANCE_TRIANGLE_FRONT_COUNTERCLOCKWISE_BIT_KHR;
    if(desc.flags & RayTracingInstanceFlags::ForceOpaque)
        vkInst.flags |= VK_GEOMETRY_INSTANCE_FORCE_OPAQUE_BIT_KHR;
    if(desc.flags & RayTracingInstanceFlags::ForceNonOpaque)
        vkInst.flags |= VK_GEOMETRY_INSTANCE_FORCE_NO_OPAQUE_BIT_KHR;

    vkInst.accelerationStructureReference = blas ? static_cast<VkDeviceAddress>(blas->getDeviceAddress()) : 0;

    RayTracingPackedInstance packed{};
    FOUNDATION_MEMCPY(&packed, sizeof(packed), &vkInst, sizeof(vkInst));
    return packed;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

