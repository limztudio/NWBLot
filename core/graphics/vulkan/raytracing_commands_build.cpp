// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "raytracing_internal.h"
#include "blas_opacity_micromap_policy.h"
#include "arena_names.h"

#include <core/common/log.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


void CommandList::buildBottomLevelAccelStruct(RayTracingAccelStruct* accelStructResource, const RayTracingGeometryDesc* geometries, usize numGeometries, RayTracingAccelStructBuildFlags::Mask buildFlags){
    constexpr TStringView s_BuildBottomLevelAccelStructOperation = FOUNDATION_TEXT("build bottom-level acceleration structure");
    constexpr TStringView s_BuildBlasOperation = FOUNDATION_TEXT("build BLAS");
    if(!recordAndValidateCommandCapability(GpuQueueCapability::Compute, s_BuildBottomLevelAccelStructOperation))
        return;
    if(!accelStructResource){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to build BLAS: acceleration structure is null"));
        return;
    }
    if(!geometries && numGeometries > 0){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to build BLAS: geometry data is null"));
        return;
    }
    if(numGeometries == 0)
        return;
    if(numGeometries > UINT32_MAX){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to build BLAS: geometry count exceeds Vulkan limit"));
        return;
    }

    if(!m_context.extensions.khrAccelerationStructure || !m_context.accelerationStructureFeatureEnabled)
        return;

    auto& as = *MakeNotNull(accelStructResource);
    if(as.m_isTopLevelAtCreation){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to build BLAS: acceleration structure is not bottom-level"));
        return;
    }
    Buffer* const backingBuffer = as.getBackingBuffer();
    if(!m_device.isAccelStructReadyForGpuUse(&as) || !backingBuffer || !isBufferAdmittedToCommandQueue(*backingBuffer)){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to build BLAS: acceleration structure storage is not ready"));
        return;
    }
    const auto vkBuildFlagsResult = VulkanDetail::ConvertAccelStructBuildFlags(buildFlags, s_BuildBlasOperation);
    if(!vkBuildFlagsResult)
        return;
    const VkBuildAccelerationStructureFlagsKHR vkBuildFlags = *vkBuildFlagsResult;

    const b8 performUpdate = (buildFlags & RayTracingAccelStructBuildFlags::PerformUpdate) != 0u;
    if(performUpdate && !(buildFlags & RayTracingAccelStructBuildFlags::AllowUpdate)){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to update BLAS: PerformUpdate requires AllowUpdate"));
        return;
    }
    if(performUpdate && !(as.m_desc.buildFlags & RayTracingAccelStructBuildFlags::AllowUpdate)){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to update BLAS: acceleration structure creation did not allow updates"));
        return;
    }

    Alloc::ScratchArena scratchArena(VulkanArenaScope::s_RayTracingArena, s_RayTracingScratchArenaBytes);

    VulkanDetail::BlasGeometryScratch blasScratch(scratchArena);
    blasScratch.resizeForBuild(numGeometries);

    using AccelStructGeometryBuildSignatureVector = Vector<AccelStructGeometryBuildSignature, Alloc::ScratchArena>;

    VulkanDetail::OpacityMicromapGeometryVector opacityMicromapGeometries(numGeometries, scratchArena);
    VulkanDetail::OpacityMicromapUsageOffsetVector opacityMicromapUsageOffsets(numGeometries, scratchArena);
    VulkanDetail::OpacityMicromapUsageVector opacityMicromapUsageCounts(scratchArena);
    AccelStructGeometryBuildSignatureVector geometrySignatures(numGeometries, scratchArena);

    b8 hasOpacityMicromap = false;
    if(!VulkanDetail::BlasOpacityMicromapPolicy::PrepareBlasOpacityMicromapUsageOffsets(m_context, geometries, numGeometries, s_BuildBlasOperation, opacityMicromapUsageOffsets, opacityMicromapUsageCounts, hasOpacityMicromap))
        return;

    const auto validateBuildInput = [&](Buffer* const buffer, const TStringView resourceName) -> b8{
        if(!buffer)
            return true;
        if(isBufferReadyForCommandQueue(buffer, VulkanDetail::s_AccelStructBuildInputUsage))
            return true;

        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to build BLAS: {} buffer is foreign or not ready"), resourceName);
        return false;
    };

    usize transformCount = 0;
    for(usize i = 0u; i < numGeometries; ++i){
        const RayTracingGeometryDesc& geometryDesc = geometries[i];
        if(geometryDesc.geometryType == RayTracingGeometryType::Triangles){
            const RayTracingGeometryTriangles& triangles = geometryDesc.geometryData.triangles;
            if(!validateBuildInput(triangles.vertexBuffer, VulkanDetail::s_TriangleVertexInputName) || !validateBuildInput(triangles.indexBuffer, VulkanDetail::s_TriangleIndexInputName))
                return;
        }
        else if(geometryDesc.geometryType == RayTracingGeometryType::AABBs){
            if(!validateBuildInput(geometryDesc.geometryData.aabbs.buffer, VulkanDetail::s_AabbInputName))
                return;
        }
        else if(geometryDesc.geometryType == RayTracingGeometryType::Spheres){
            const RayTracingGeometrySpheres& spheres = geometryDesc.geometryData.spheres;
            if(!validateBuildInput(spheres.vertexBuffer, VulkanDetail::s_SphereVertexInputName) || !validateBuildInput(spheres.indexBuffer, VulkanDetail::s_SphereIndexInputName))
                return;
        }
        else if(geometryDesc.geometryType == RayTracingGeometryType::Lss){
            const RayTracingGeometryLss& lss = geometryDesc.geometryData.lss;
            if(!validateBuildInput(lss.vertexBuffer, VulkanDetail::s_LssVertexInputName) || !validateBuildInput(lss.indexBuffer, VulkanDetail::s_LssIndexInputName))
                return;
        }

        blasScratch.transformOffsets[i] = Limit<usize>::s_Max;
        const auto geometry = VulkanDetail::FillBlasGeometryForSizeQuery(m_context, geometries[i], s_BuildBlasOperation, true);
        if(!geometry)
            return;
        blasScratch.assignGeometry(i, *geometry);
        if(geometries[i].geometryType == RayTracingGeometryType::Triangles && geometries[i].geometryData.triangles.opacityMicromap){
            const RayTracingGeometryTriangles& triangles = geometries[i].geometryData.triangles;
            OpacityMicromap* const opacityMicromap = triangles.opacityMicromap;
            if(&opacityMicromap->m_context != &m_context){
                NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to build BLAS: triangle opacity micromap belongs to another device"));
                return;
            }
            if(!m_currentCmdBuf->hasPendingOpacityMicromapBuild(*opacityMicromap) && !opacityMicromap->m_acceptedConstructed.load(MemoryOrder::acquire)){
                NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to build BLAS: triangle opacity micromap has not been constructed by an accepted or earlier same-command-buffer build"));
                return;
            }

            Buffer* const micromapStorage = opacityMicromap->m_dataBuffer.get();
            if(!isBufferReadyForCommandQueue(micromapStorage, VulkanDetail::s_MicromapStorageUsage)){
                NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to build BLAS: triangle opacity micromap storage is not ready"));
                return;
            }

            const auto ommIndexFormat = VulkanDetail::BlasOpacityMicromapPolicy::ResolveOpacityMicromapIndexFormat(triangles.ommIndexFormat, s_BuildBlasOperation);
            if(!ommIndexFormat)
                return;
            const VkIndexType ommIndexType = ommIndexFormat->indexType;
            const u64 ommIndexStride = ommIndexFormat->indexStride;
            if(ommIndexType == VK_INDEX_TYPE_NONE_KHR && (triangles.ommIndexBuffer || triangles.ommIndexBufferOffset != 0u)){
                NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to build BLAS: implicit triangle OMM indices cannot specify a buffer"));
                return;
            }

            VkDeviceAddress ommIndexAddress = 0u;
            if(ommIndexType != VK_INDEX_TYPE_NONE_KHR){
                if(!triangles.ommIndexBuffer){
                    NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to build BLAS: triangle OMM index buffer is null"));
                    return;
                }
                if(!validateBuildInput(triangles.ommIndexBuffer, FOUNDATION_TEXT("triangle OMM index")))
                    return;

                const BufferDesc& ommIndexDesc = triangles.ommIndexBuffer->getCreationDescription();
                const u64 ommIndexByteSize = static_cast<u64>(blasScratch.primitiveCounts[i]) * ommIndexStride;
                const u64 validatedOmmIndexByteSize = ommIndexByteSize != 0u ? ommIndexByteSize : 1u;
                if(!ommIndexDesc.isAccelStructBuildInput){
                    NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to build BLAS: triangle OMM index buffer lacks build-input provenance"));
                    return;
                }
                if(!VulkanDetail::IsBufferRangeInBounds(ommIndexDesc, triangles.ommIndexBufferOffset, validatedOmmIndexByteSize)){
                    NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to build BLAS: triangle OMM index buffer range is outside the buffer"));
                    return;
                }

                const VkDeviceAddress ommIndexBaseAddress = triangles.ommIndexBuffer->getGpuVirtualAddress();
                if(ommIndexBaseAddress > Limit<u64>::s_Max - triangles.ommIndexBufferOffset){
                    NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to build BLAS: triangle OMM index buffer address overflows"));
                    return;
                }
                ommIndexAddress = ommIndexBaseAddress + triangles.ommIndexBufferOffset;
                if(ommIndexAddress == 0u || ommIndexAddress % ommIndexStride != 0u){
                    NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to build BLAS: triangle OMM index device address is misaligned"));
                    return;
                }
            }

            if(!VulkanDetail::BlasOpacityMicromapPolicy::ValidateOpacityMicromapStorageAndFillUsages(
                triangles,
                ommIndexType,
                ommIndexStride,
                ommIndexAddress,
                opacityMicromapUsageOffsets[i],
                s_BuildBlasOperation,
                opacityMicromapUsageCounts,
                opacityMicromapGeometries[i]
            )){
                return;
            }
        }
        if(geometries[i].useTransform){
            if(geometries[i].geometryType != RayTracingGeometryType::Triangles){
                NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to build BLAS: only triangle geometry supports per-geometry transforms"));
                return;
            }
            ++transformCount;
        }

        geometrySignatures[i] = VulkanDetail::MakeAccelStructGeometryBuildSignature(blasScratch.geometries[i], &blasScratch.spheresData[i], &blasScratch.lssData[i], blasScratch.primitiveCounts[i], geometries[i].useTransform);
    }

    if(performUpdate && hasOpacityMicromap){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to update BLAS: opacity-micromap geometry updates are unsupported"));
        return;
    }

    const auto hasPriorBuildResult = validateAccelStructBuildSignature(
        as,
        VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR,
        vkBuildFlags,
        geometrySignatures.data(),
        geometrySignatures.size(),
        performUpdate,
        performUpdate ? FOUNDATION_TEXT("update BLAS") : s_BuildBlasOperation
    );
    if(!hasPriorBuildResult)
        return;
    const b8 hasPriorBuild = *hasPriorBuildResult;

    VulkanDetail::BlasOpacityMicromapPolicy::AttachBlasOpacityMicromapGeometries(geometries, numGeometries, opacityMicromapUsageOffsets, opacityMicromapUsageCounts, opacityMicromapGeometries, blasScratch);

    VkDeviceAddress transformBaseAddress = 0;
    if(transformCount > 0){
        if(transformCount > Limit<usize>::s_Max / sizeof(VkTransformMatrixKHR)){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to build BLAS: transform buffer size overflows"));
            return;
        }

        const usize transformBufferSize = transformCount * sizeof(VkTransformMatrixKHR);
        constexpr u32 s_TransformDeviceAddressAlignment = 16u;
        const auto transformInput = suballocateBuildInput(static_cast<u64>(transformBufferSize), s_TransformDeviceAddressAlignment, FOUNDATION_TEXT("allocate BLAS transform input"));
        if(!transformInput)
            return;
        const auto mappedTransforms = MakeNotNull(static_cast<u8*>(transformInput->cpuAddress));

        usize transformIndex = 0;
        for(usize i = 0u; i < numGeometries; ++i){
            if(!geometries[i].useTransform)
                continue;

            const usize transformOffset = transformIndex * sizeof(VkTransformMatrixKHR);
            FOUNDATION_MEMCPY(mappedTransforms.get() + transformOffset, sizeof(VkTransformMatrixKHR), &geometries[i].transform, sizeof(VkTransformMatrixKHR));
            blasScratch.transformOffsets[i] = transformOffset;
            ++transformIndex;
        }

        transformBaseAddress = VulkanDetail::GetBufferDeviceAddress(transformInput->buffer.get(), transformInput->offset);
    }

    auto buildGeometry = [&](usize i)noexcept{
        const auto& geomDesc = geometries[i];

        VkAccelerationStructureBuildRangeInfoKHR rangeInfo = {};
        const u32 primitiveCount = blasScratch.primitiveCounts[i];

        if(geomDesc.geometryType == RayTracingGeometryType::Triangles){
            const auto& triangles = geomDesc.geometryData.triangles;

            blasScratch.geometries[i].geometry.triangles.vertexData.deviceAddress = VulkanDetail::GetBufferDeviceAddress(triangles.vertexBuffer, triangles.vertexOffset);
            if(blasScratch.transformOffsets[i] != Limit<usize>::s_Max)
                blasScratch.geometries[i].geometry.triangles.transformData.deviceAddress = transformBaseAddress + static_cast<u64>(blasScratch.transformOffsets[i]);

            if(triangles.indexBuffer)
                blasScratch.geometries[i].geometry.triangles.indexData.deviceAddress = VulkanDetail::GetBufferDeviceAddress(triangles.indexBuffer, triangles.indexOffset);

            rangeInfo.primitiveCount = primitiveCount;
        }
        else if(geomDesc.geometryType == RayTracingGeometryType::AABBs){
            const auto& aabbs = geomDesc.geometryData.aabbs;

            blasScratch.geometries[i].geometry.aabbs.data.deviceAddress = VulkanDetail::GetBufferDeviceAddress(aabbs.buffer, aabbs.offset);
            rangeInfo.primitiveCount = primitiveCount;
        }
        else if(geomDesc.geometryType == RayTracingGeometryType::Spheres){
            const auto& spheres = geomDesc.geometryData.spheres;

            blasScratch.spheresData[i].vertexData.deviceAddress = VulkanDetail::GetBufferDeviceAddress(spheres.vertexBuffer, spheres.vertexPositionOffset);
            blasScratch.spheresData[i].radiusData.deviceAddress = VulkanDetail::GetBufferDeviceAddress(spheres.vertexBuffer, spheres.vertexRadiusOffset);
            if(spheres.indexBuffer)
                blasScratch.spheresData[i].indexData.deviceAddress = VulkanDetail::GetBufferDeviceAddress(spheres.indexBuffer, spheres.indexOffset);
            rangeInfo.primitiveCount = primitiveCount;
        }
        else if(geomDesc.geometryType == RayTracingGeometryType::Lss){
            const auto& lss = geomDesc.geometryData.lss;

            blasScratch.lssData[i].vertexData.deviceAddress = VulkanDetail::GetBufferDeviceAddress(lss.vertexBuffer, lss.vertexPositionOffset);
            blasScratch.lssData[i].radiusData.deviceAddress = VulkanDetail::GetBufferDeviceAddress(lss.vertexBuffer, lss.vertexRadiusOffset);
            if(lss.indexBuffer)
                blasScratch.lssData[i].indexData.deviceAddress = VulkanDetail::GetBufferDeviceAddress(lss.indexBuffer, lss.indexOffset);
            rangeInfo.primitiveCount = primitiveCount;
        }

        blasScratch.rangeInfos[i] = rangeInfo;
    };

    if(taskScheduler().isParallelEnabled() && numGeometries >= s_ParallelGeometryThreshold){
        const auto parallelWork = taskScheduler().parallelFor(static_cast<usize>(0), numGeometries, s_GeometryGrainSize, buildGeometry);
        if(!parallelWork){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: acceleration-structure preparation rejected CPU work: {}"), static_cast<u32>(parallelWork.error()));
            m_commandRecordingFailed = true;
            m_recordingFastCapabilityMask = 0u;
            return;
        }
    }
    else{
        for(usize i = 0u; i < numGeometries; ++i)
            buildGeometry(i);
    }

    auto buildInfo = VulkanDetail::MakeVkStruct<VkAccelerationStructureBuildGeometryInfoKHR>(VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR);
    buildInfo.type = VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;
    buildInfo.flags = vkBuildFlags;
    buildInfo.mode = performUpdate ? VK_BUILD_ACCELERATION_STRUCTURE_MODE_UPDATE_KHR : VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
    buildInfo.srcAccelerationStructure = performUpdate ? as.m_accelStruct : VK_NULL_HANDLE;
    buildInfo.dstAccelerationStructure = as.m_accelStruct;
    buildInfo.geometryCount = static_cast<u32>(blasScratch.geometries.size());
    buildInfo.pGeometries = blasScratch.geometries.data();

    auto sizeInfo = VulkanDetail::MakeVkStruct<VkAccelerationStructureBuildSizesInfoKHR>(VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR);
    m_context.deviceDispatch.vkGetAccelerationStructureBuildSizesKHR(m_context.device, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR, &buildInfo, blasScratch.primitiveCounts.data(), &sizeInfo);

    auto* asBuffer = as.m_buffer.get();
    if(!asBuffer || asBuffer->getCreationDescription().byteSize < sizeInfo.accelerationStructureSize){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to build BLAS: acceleration structure storage is too small"));
        FOUNDATION_ASSERT_MSG(false, FOUNDATION_TEXT("Vulkan: Failed to build BLAS: acceleration structure storage is too small"));
        return;
    }

    const VkDeviceSize scratchSize = performUpdate ? sizeInfo.updateScratchSize : sizeInfo.buildScratchSize;
    const u64 scratchAlignment = Max<u64>(static_cast<u64>(m_context.accelStructProperties.minAccelerationStructureScratchOffsetAlignment), 1u);
    const auto scratchAddressResult = suballocateBuildScratchAddress(scratchSize, scratchAlignment, FOUNDATION_TEXT("allocate BLAS scratch buffer"));
    if(!scratchAddressResult)
        return;
    buildInfo.scratchData.deviceAddress = *scratchAddressResult;

    if(m_enableAutomaticBarriers){
        BarrierBatchScope barrierBatch(*this);
        Vector<Buffer*, Alloc::ScratchArena> buildInputBuffers(scratchArena);
        buildInputBuffers.reserve(numGeometries * 3u);
        const auto transitionBuildInput = [&](Buffer* const buffer){
            if(!buffer)
                return;
            for(Buffer* const seen : buildInputBuffers){
                if(seen == buffer)
                    return;
            }
            buildInputBuffers.push_back(buffer);
            ensureReadOnlyBufferState(*buffer, ResourceStates::AccelStructBuildInput);
        };

        for(usize i = 0u; i < numGeometries; ++i){
            const RayTracingGeometryDesc& geomDesc = geometries[i];
            if(geomDesc.geometryType == RayTracingGeometryType::Triangles){
                const RayTracingGeometryTriangles& triangles = geomDesc.geometryData.triangles;
                transitionBuildInput(triangles.vertexBuffer);
                transitionBuildInput(triangles.indexBuffer);
                transitionBuildInput(triangles.ommIndexBuffer);
            }
            else if(geomDesc.geometryType == RayTracingGeometryType::AABBs){
                transitionBuildInput(geomDesc.geometryData.aabbs.buffer);
            }
            else if(geomDesc.geometryType == RayTracingGeometryType::Spheres){
                const RayTracingGeometrySpheres& spheres = geomDesc.geometryData.spheres;
                transitionBuildInput(spheres.vertexBuffer);
                transitionBuildInput(spheres.indexBuffer);
            }
            else if(geomDesc.geometryType == RayTracingGeometryType::Lss){
                const RayTracingGeometryLss& lss = geomDesc.geometryData.lss;
                transitionBuildInput(lss.vertexBuffer);
                transitionBuildInput(lss.indexBuffer);
            }
        }
    }
    if(m_commandRecordingFailed)
        return;

    if(hasPriorBuild){
        auto reuseBarrier = VulkanDetail::MakeVkStruct<VkMemoryBarrier2>(VK_STRUCTURE_TYPE_MEMORY_BARRIER_2);
        reuseBarrier.srcStageMask = VK_PIPELINE_STAGE_2_ACCELERATION_STRUCTURE_BUILD_BIT_KHR;
        reuseBarrier.srcAccessMask = VK_ACCESS_2_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
        reuseBarrier.dstStageMask = VK_PIPELINE_STAGE_2_ACCELERATION_STRUCTURE_BUILD_BIT_KHR;
        reuseBarrier.dstAccessMask = VK_ACCESS_2_ACCELERATION_STRUCTURE_WRITE_BIT_KHR | VK_ACCESS_2_ACCELERATION_STRUCTURE_READ_BIT_KHR;

        executePipelineBarrier({ &reuseBarrier, 1u }, {}, {});
    }

    if(hasOpacityMicromap){
        auto micromapBarrier = VulkanDetail::MakeVkStruct<VkMemoryBarrier2>(VK_STRUCTURE_TYPE_MEMORY_BARRIER_2);
        micromapBarrier.srcStageMask = VK_PIPELINE_STAGE_2_MICROMAP_BUILD_BIT_EXT;
        micromapBarrier.srcAccessMask = VK_ACCESS_2_MICROMAP_WRITE_BIT_EXT;
        micromapBarrier.dstStageMask = VK_PIPELINE_STAGE_2_ACCELERATION_STRUCTURE_BUILD_BIT_KHR;
        micromapBarrier.dstAccessMask = VK_ACCESS_2_MICROMAP_READ_BIT_EXT;

        executePipelineBarrier({ &micromapBarrier, 1u }, {}, {});
    }
    if(m_commandRecordingFailed)
        return;

    const VkAccelerationStructureBuildRangeInfoKHR* pRangeInfos = blasScratch.rangeInfos.data();
    if(!m_currentCmdBuf->appendPendingAccelStructBuildCommit(as, VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR, vkBuildFlags, geometrySignatures)){
        rejectCommandRecording(s_BuildBottomLevelAccelStructOperation, VulkanDetail::s_RetainBuildSignatureFailedReason);
        return;
    }
    m_context.deviceDispatch.vkCmdBuildAccelerationStructuresKHR(m_currentCmdBuf->m_cmdBuf, 1, &buildInfo, &pRangeInfos);
    if(!m_stateTracker.isPermanentBuffer(*asBuffer))
        m_stateTracker.beginTrackingTransientBuffer(*asBuffer, ResourceStates::AccelStructWrite, s_EntireBuffer, false, true);

    for(usize i = 0u; i < numGeometries; ++i){
        const RayTracingGeometryDesc& geomDesc = geometries[i];
        if(geomDesc.geometryType == RayTracingGeometryType::Triangles){
            const RayTracingGeometryTriangles& triangles = geomDesc.geometryData.triangles;
            if(triangles.vertexBuffer)
                retainResource(triangles.vertexBuffer);
            if(triangles.indexBuffer)
                retainResource(triangles.indexBuffer);
            if(triangles.opacityMicromap)
                retainResource(triangles.opacityMicromap);
            if(triangles.ommIndexBuffer)
                retainResource(triangles.ommIndexBuffer);
        }
        else if(geomDesc.geometryType == RayTracingGeometryType::AABBs){
            const RayTracingGeometryAABBs& aabbs = geomDesc.geometryData.aabbs;
            if(aabbs.buffer)
                retainResource(aabbs.buffer);
        }
        else if(geomDesc.geometryType == RayTracingGeometryType::Spheres){
            const RayTracingGeometrySpheres& spheres = geomDesc.geometryData.spheres;
            if(spheres.vertexBuffer)
                retainResource(spheres.vertexBuffer);
            if(spheres.indexBuffer)
                retainResource(spheres.indexBuffer);
        }
        else if(geomDesc.geometryType == RayTracingGeometryType::Lss){
            const RayTracingGeometryLss& lss = geomDesc.geometryData.lss;
            if(lss.vertexBuffer)
                retainResource(lss.vertexBuffer);
            if(lss.indexBuffer)
                retainResource(lss.indexBuffer);
        }
    }
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

