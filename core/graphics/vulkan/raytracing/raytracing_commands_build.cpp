// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "raytracing_internal.h"
#include "blas_opacity_micromap_policy.h"
#include <core/graphics/vulkan/arena_names.h>

#include <core/common/log.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


void CommandList::buildBottomLevelAccelStruct(RayTracingAccelStruct* accelStructResource, const RayTracingGeometryDesc* geometries, usize numGeometries, RayTracingAccelStructBuildFlags::Mask buildFlags){
    RayTracingBottomLevelBuildDesc desc;
    desc.accelStruct = accelStructResource;
    desc.geometries = geometries;
    desc.numGeometries = numGeometries;
    desc.buildFlags = buildFlags;
    buildBottomLevelAccelStructs(&desc, 1u);
}

void CommandList::buildBottomLevelAccelStructs(const RayTracingBottomLevelBuildDesc* builds, usize numBuilds){
    constexpr TStringView s_BuildBottomLevelAccelStructOperation = FOUNDATION_TEXT("build bottom-level acceleration structure");
    constexpr TStringView s_BuildBlasOperation = FOUNDATION_TEXT("build BLAS");
    if(!recordAndValidateCommandCapability(GpuQueueCapability::Compute, s_BuildBottomLevelAccelStructOperation))
        return;
    if(!builds && numBuilds > 0u){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to build BLAS: build descriptor array is null"));
        return;
    }
    if(numBuilds == 0u)
        return;

    b8 hasNonEmptyBuild = false;
    for(usize buildIndex = 0u; buildIndex < numBuilds; ++buildIndex){
        const RayTracingBottomLevelBuildDesc& desc = builds[buildIndex];
        if(!desc.accelStruct){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to build BLAS: acceleration structure is null"));
            return;
        }
        if(!desc.geometries && desc.numGeometries > 0u){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to build BLAS: geometry data is null"));
            return;
        }
        if(desc.numGeometries == 0u)
            continue;
        if(desc.numGeometries > UINT32_MAX){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to build BLAS: geometry count exceeds Vulkan limit"));
            return;
        }
        hasNonEmptyBuild = true;
    }
    if(!hasNonEmptyBuild)
        return;

    if(!m_context.extensions.khrAccelerationStructure || !m_context.accelerationStructureFeatureEnabled)
        return;

    struct PreparedBlasBuild{
        AccelStruct* accelStruct = nullptr;
        Buffer* asBuffer = nullptr;
        const RayTracingGeometryDesc* geometries = nullptr;
        usize numGeometries = 0u;
        usize geometryOffset = 0u;
        VkBuildAccelerationStructureFlagsKHR vkBuildFlags = 0u;
        b8 performUpdate = false;
        b8 hasOpacityMicromap = false;
    };

    const u64 scratchAlignment = Max<u64>(static_cast<u64>(m_context.accelStructProperties.minAccelerationStructureScratchOffsetAlignment), 1u);
    const auto validateBuildInput = [&](Buffer* const buffer, const TStringView resourceName) -> b8{
        if(!buffer)
            return true;
        if(isBufferReadyForCommandQueue(buffer, VulkanDetail::s_AccelStructBuildInputUsage))
            return true;

        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to build BLAS: {} buffer is foreign or not ready"), resourceName);
        return false;
    };

    usize chunkStart = 0u;
    while(chunkStart < numBuilds){
        while(chunkStart < numBuilds && builds[chunkStart].numGeometries == 0u)
            ++chunkStart;
        if(chunkStart >= numBuilds)
            break;

        usize chunkEnd = chunkStart;
        usize chunkBuildCount = 0u;
        usize totalGeometries = 0u;
        while(chunkEnd < numBuilds){
            const RayTracingBottomLevelBuildDesc& candidate = builds[chunkEnd];
            if(candidate.numGeometries == 0u){
                ++chunkEnd;
                continue;
            }
            if(chunkBuildCount == UINT32_MAX || candidate.numGeometries > Limit<usize>::s_Max - totalGeometries)
                break;

            b8 duplicateTarget = false;
            for(usize priorIndex = chunkStart; priorIndex < chunkEnd; ++priorIndex){
                if(builds[priorIndex].numGeometries != 0u && builds[priorIndex].accelStruct == candidate.accelStruct){
                    duplicateTarget = true;
                    break;
                }
            }
            if(duplicateTarget)
                break;

            totalGeometries += candidate.numGeometries;
            ++chunkBuildCount;
            ++chunkEnd;
        }

        constexpr usize s_MaxInlineArenaEstimateGeometries = 1024u * 1024u;
        usize scratchArenaBytes = s_RayTracingScratchArenaBytes;
        if(totalGeometries <= s_MaxInlineArenaEstimateGeometries && chunkBuildCount <= s_MaxInlineArenaEstimateGeometries){
            const usize estimatedBytes = totalGeometries * 512u + chunkBuildCount * 256u;
            scratchArenaBytes = Max<usize>(s_RayTracingScratchArenaBytes, estimatedBytes);
        }
        Alloc::ScratchArena scratchArena(VulkanArenaScope::s_RayTracingArena, scratchArenaBytes);

        VulkanDetail::BlasGeometryScratch blasScratch(scratchArena);
        blasScratch.resizeForBuild(totalGeometries);

        using AccelStructGeometryBuildSignatureVector = Vector<AccelStructGeometryBuildSignature, Alloc::ScratchArena>;

        VulkanDetail::OpacityMicromapGeometryVector opacityMicromapGeometries(totalGeometries, scratchArena);
        VulkanDetail::OpacityMicromapUsageOffsetVector opacityMicromapUsageOffsets(totalGeometries, scratchArena);
        VulkanDetail::OpacityMicromapUsageVector opacityMicromapUsageCounts(scratchArena);
        AccelStructGeometryBuildSignatureVector geometrySignatures(totalGeometries, scratchArena);
        Vector<VkAccelerationStructureBuildGeometryInfoKHR, Alloc::ScratchArena> buildInfos(chunkBuildCount, scratchArena);
        Vector<const VkAccelerationStructureBuildRangeInfoKHR*, Alloc::ScratchArena> rangeInfoPtrs(chunkBuildCount, scratchArena);
        Vector<PreparedBlasBuild, Alloc::ScratchArena> preparedBuilds(scratchArena);
        preparedBuilds.reserve(chunkBuildCount);

        usize totalOpacityMicromapUsageCount = 0u;
        usize geometryCursor = 0u;
        b8 chunkHasOpacityMicromap = false;
        for(usize buildIndex = chunkStart; buildIndex < chunkEnd; ++buildIndex){
            const RayTracingBottomLevelBuildDesc& desc = builds[buildIndex];
            if(desc.numGeometries == 0u)
                continue;

            auto& as = *MakeNotNull(desc.accelStruct);
            if(as.m_isTopLevelAtCreation){
                NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to build BLAS: acceleration structure is not bottom-level"));
                return;
            }
            Buffer* const backingBuffer = as.getBackingBuffer();
            if(!m_device.isAccelStructReadyForGpuUse(&as) || !backingBuffer || !isBufferAdmittedToCommandQueue(*backingBuffer)){
                NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to build BLAS: acceleration structure storage is not ready"));
                return;
            }
            const auto vkBuildFlagsResult = VulkanDetail::ConvertAccelStructBuildFlags(desc.buildFlags, s_BuildBlasOperation);
            if(!vkBuildFlagsResult)
                return;
            const VkBuildAccelerationStructureFlagsKHR vkBuildFlags = *vkBuildFlagsResult;

            const b8 performUpdate = (desc.buildFlags & RayTracingAccelStructBuildFlags::PerformUpdate) != 0u;
            if(performUpdate && !(desc.buildFlags & RayTracingAccelStructBuildFlags::AllowUpdate)){
                NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to update BLAS: PerformUpdate requires AllowUpdate"));
                return;
            }
            if(performUpdate && !(as.m_desc.buildFlags & RayTracingAccelStructBuildFlags::AllowUpdate)){
                NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to update BLAS: acceleration structure creation did not allow updates"));
                return;
            }

            b8 hasOpacityMicromap = false;
            if(!VulkanDetail::PrepareBlasOpacityMicromapUsageOffsetsRange(
                m_context,
                desc.geometries,
                desc.numGeometries,
                geometryCursor,
                s_BuildBlasOperation,
                opacityMicromapUsageOffsets,
                totalOpacityMicromapUsageCount,
                hasOpacityMicromap
            )){
                return;
            }

            PreparedBlasBuild prepared;
            prepared.accelStruct = &as;
            prepared.asBuffer = as.m_buffer.get();
            prepared.geometries = desc.geometries;
            prepared.numGeometries = desc.numGeometries;
            prepared.geometryOffset = geometryCursor;
            prepared.vkBuildFlags = vkBuildFlags;
            prepared.performUpdate = performUpdate;
            prepared.hasOpacityMicromap = hasOpacityMicromap;
            preparedBuilds.push_back(prepared);

            chunkHasOpacityMicromap = chunkHasOpacityMicromap || hasOpacityMicromap;
            geometryCursor += desc.numGeometries;
        }
        opacityMicromapUsageCounts.resize(totalOpacityMicromapUsageCount);

        usize totalTransformCount = 0u;
        b8 chunkHasPriorBuild = false;
        for(const PreparedBlasBuild& item : preparedBuilds){
            for(usize localIndex = 0u; localIndex < item.numGeometries; ++localIndex){
                const usize globalIndex = item.geometryOffset + localIndex;
                const RayTracingGeometryDesc& geometryDesc = item.geometries[localIndex];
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

                blasScratch.transformOffsets[globalIndex] = Limit<usize>::s_Max;
                const auto geometry = VulkanDetail::FillBlasGeometryForSizeQuery(m_context, geometryDesc, s_BuildBlasOperation, true);
                if(!geometry)
                    return;
                blasScratch.assignGeometry(globalIndex, *geometry);
                if(geometryDesc.geometryType == RayTracingGeometryType::Triangles && geometryDesc.geometryData.triangles.opacityMicromap){
                    const RayTracingGeometryTriangles& triangles = geometryDesc.geometryData.triangles;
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
                        const u64 ommIndexByteSize = static_cast<u64>(blasScratch.primitiveCounts[globalIndex]) * ommIndexStride;
                        u64 validatedOmmIndexByteSize = 1u;
                        if(ommIndexByteSize != 0u)
                            validatedOmmIndexByteSize = ommIndexByteSize;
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
                        opacityMicromapUsageOffsets[globalIndex],
                        s_BuildBlasOperation,
                        opacityMicromapUsageCounts,
                        opacityMicromapGeometries[globalIndex]
                    )){
                        return;
                    }
                }
                if(geometryDesc.useTransform){
                    if(geometryDesc.geometryType != RayTracingGeometryType::Triangles){
                        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to build BLAS: only triangle geometry supports per-geometry transforms"));
                        return;
                    }
                    ++totalTransformCount;
                }

                geometrySignatures[globalIndex] = VulkanDetail::MakeAccelStructGeometryBuildSignature(
                    blasScratch.geometries[globalIndex],
                    &blasScratch.spheresData[globalIndex],
                    &blasScratch.lssData[globalIndex],
                    blasScratch.primitiveCounts[globalIndex],
                    geometryDesc.useTransform
                );
            }

            if(item.performUpdate && item.hasOpacityMicromap){
                NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to update BLAS: opacity-micromap geometry updates are unsupported"));
                return;
            }

            TStringView signatureOperation = s_BuildBlasOperation;
            if(item.performUpdate)
                signatureOperation = FOUNDATION_TEXT("update BLAS");
            const auto hasPriorBuildResult = validateAccelStructBuildSignature(
                *item.accelStruct,
                VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR,
                item.vkBuildFlags,
                geometrySignatures.data() + item.geometryOffset,
                item.numGeometries,
                item.performUpdate,
                signatureOperation
            );
            if(!hasPriorBuildResult)
                return;
            chunkHasPriorBuild = chunkHasPriorBuild || *hasPriorBuildResult;

            VulkanDetail::AttachBlasOpacityMicromapGeometriesRange(
                item.geometries,
                item.numGeometries,
                item.geometryOffset,
                opacityMicromapUsageOffsets,
                opacityMicromapUsageCounts,
                opacityMicromapGeometries,
                blasScratch
            );
        }

        VkDeviceAddress transformBaseAddress = 0u;
        if(totalTransformCount > 0u){
            if(totalTransformCount > Limit<usize>::s_Max / sizeof(VkTransformMatrixKHR)){
                NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to build BLAS: transform buffer size overflows"));
                return;
            }

            const usize transformBufferSize = totalTransformCount * sizeof(VkTransformMatrixKHR);
            constexpr u32 s_TransformDeviceAddressAlignment = 16u;
            const auto transformInput = suballocateBuildInput(static_cast<u64>(transformBufferSize), s_TransformDeviceAddressAlignment, FOUNDATION_TEXT("allocate BLAS transform input"));
            if(!transformInput)
                return;
            const auto mappedTransforms = MakeNotNull(static_cast<u8*>(transformInput->cpuAddress));

            usize transformIndex = 0u;
            for(const PreparedBlasBuild& item : preparedBuilds){
                for(usize localIndex = 0u; localIndex < item.numGeometries; ++localIndex){
                    if(!item.geometries[localIndex].useTransform)
                        continue;

                    const usize globalIndex = item.geometryOffset + localIndex;
                    const usize transformOffset = transformIndex * sizeof(VkTransformMatrixKHR);
                    FOUNDATION_MEMCPY(mappedTransforms.get() + transformOffset, sizeof(VkTransformMatrixKHR), &item.geometries[localIndex].transform, sizeof(VkTransformMatrixKHR));
                    blasScratch.transformOffsets[globalIndex] = transformOffset;
                    ++transformIndex;
                }
            }

            transformBaseAddress = VulkanDetail::GetBufferDeviceAddress(transformInput->buffer.get(), transformInput->offset);
        }

        for(const PreparedBlasBuild& item : preparedBuilds){
            auto buildGeometry = [&](usize localIndex)noexcept{
                const usize globalIndex = item.geometryOffset + localIndex;
                const auto& geomDesc = item.geometries[localIndex];

                VkAccelerationStructureBuildRangeInfoKHR rangeInfo = {};
                const u32 primitiveCount = blasScratch.primitiveCounts[globalIndex];

                if(geomDesc.geometryType == RayTracingGeometryType::Triangles){
                    const auto& triangles = geomDesc.geometryData.triangles;

                    blasScratch.geometries[globalIndex].geometry.triangles.vertexData.deviceAddress = VulkanDetail::GetBufferDeviceAddress(triangles.vertexBuffer, triangles.vertexOffset);
                    if(blasScratch.transformOffsets[globalIndex] != Limit<usize>::s_Max)
                        blasScratch.geometries[globalIndex].geometry.triangles.transformData.deviceAddress = transformBaseAddress + static_cast<u64>(blasScratch.transformOffsets[globalIndex]);

                    if(triangles.indexBuffer)
                        blasScratch.geometries[globalIndex].geometry.triangles.indexData.deviceAddress = VulkanDetail::GetBufferDeviceAddress(triangles.indexBuffer, triangles.indexOffset);

                    rangeInfo.primitiveCount = primitiveCount;
                }
                else if(geomDesc.geometryType == RayTracingGeometryType::AABBs){
                    const auto& aabbs = geomDesc.geometryData.aabbs;

                    blasScratch.geometries[globalIndex].geometry.aabbs.data.deviceAddress = VulkanDetail::GetBufferDeviceAddress(aabbs.buffer, aabbs.offset);
                    rangeInfo.primitiveCount = primitiveCount;
                }
                else if(geomDesc.geometryType == RayTracingGeometryType::Spheres){
                    const auto& spheres = geomDesc.geometryData.spheres;

                    blasScratch.spheresData[globalIndex].vertexData.deviceAddress = VulkanDetail::GetBufferDeviceAddress(spheres.vertexBuffer, spheres.vertexPositionOffset);
                    blasScratch.spheresData[globalIndex].radiusData.deviceAddress = VulkanDetail::GetBufferDeviceAddress(spheres.vertexBuffer, spheres.vertexRadiusOffset);
                    if(spheres.indexBuffer)
                        blasScratch.spheresData[globalIndex].indexData.deviceAddress = VulkanDetail::GetBufferDeviceAddress(spheres.indexBuffer, spheres.indexOffset);
                    rangeInfo.primitiveCount = primitiveCount;
                }
                else if(geomDesc.geometryType == RayTracingGeometryType::Lss){
                    const auto& lss = geomDesc.geometryData.lss;

                    blasScratch.lssData[globalIndex].vertexData.deviceAddress = VulkanDetail::GetBufferDeviceAddress(lss.vertexBuffer, lss.vertexPositionOffset);
                    blasScratch.lssData[globalIndex].radiusData.deviceAddress = VulkanDetail::GetBufferDeviceAddress(lss.vertexBuffer, lss.vertexRadiusOffset);
                    if(lss.indexBuffer)
                        blasScratch.lssData[globalIndex].indexData.deviceAddress = VulkanDetail::GetBufferDeviceAddress(lss.indexBuffer, lss.indexOffset);
                    rangeInfo.primitiveCount = primitiveCount;
                }

                blasScratch.rangeInfos[globalIndex] = rangeInfo;
            };

            if(taskScheduler().isParallelEnabled() && item.numGeometries >= s_ParallelGeometryThreshold){
                const auto parallelWork = taskScheduler().parallelFor(static_cast<usize>(0), item.numGeometries, s_GeometryGrainSize, buildGeometry);
                if(!parallelWork){
                    NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: acceleration-structure preparation rejected CPU work: {}"), static_cast<u32>(parallelWork.error()));
                    m_commandRecordingFailed = true;
                    m_recordingFastCapabilityMask = 0u;
                    return;
                }
            }
            else{
                for(usize localIndex = 0u; localIndex < item.numGeometries; ++localIndex)
                    buildGeometry(localIndex);
            }
        }

        for(usize buildIndex = 0u; buildIndex < preparedBuilds.size(); ++buildIndex){
            const PreparedBlasBuild& item = preparedBuilds[buildIndex];
            auto& buildInfo = buildInfos[buildIndex];
            buildInfo = VulkanDetail::MakeVkStruct<VkAccelerationStructureBuildGeometryInfoKHR>(VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR);
            buildInfo.type = VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;
            buildInfo.flags = item.vkBuildFlags;
            if(item.performUpdate){
                buildInfo.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_UPDATE_KHR;
                buildInfo.srcAccelerationStructure = item.accelStruct->m_accelStruct;
            }
            else{
                buildInfo.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
                buildInfo.srcAccelerationStructure = VK_NULL_HANDLE;
            }
            buildInfo.dstAccelerationStructure = item.accelStruct->m_accelStruct;
            buildInfo.geometryCount = static_cast<u32>(item.numGeometries);
            buildInfo.pGeometries = blasScratch.geometries.data() + item.geometryOffset;

            auto sizeInfo = VulkanDetail::MakeVkStruct<VkAccelerationStructureBuildSizesInfoKHR>(VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR);
            m_context.deviceDispatch.vkGetAccelerationStructureBuildSizesKHR(
                m_context.device,
                VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR,
                &buildInfo,
                blasScratch.primitiveCounts.data() + item.geometryOffset,
                &sizeInfo
            );

            if(!item.asBuffer || item.asBuffer->getCreationDescription().byteSize < sizeInfo.accelerationStructureSize){
                NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to build BLAS: acceleration structure storage is too small"));
                FOUNDATION_ASSERT_MSG(false, FOUNDATION_TEXT("Vulkan: Failed to build BLAS: acceleration structure storage is too small"));
                return;
            }

            VkDeviceSize scratchSize = sizeInfo.buildScratchSize;
            if(item.performUpdate)
                scratchSize = sizeInfo.updateScratchSize;
            const auto scratchAddressResult = suballocateBuildScratchAddress(scratchSize, scratchAlignment, FOUNDATION_TEXT("allocate BLAS scratch buffer"));
            if(!scratchAddressResult)
                return;
            buildInfo.scratchData.deviceAddress = *scratchAddressResult;
            rangeInfoPtrs[buildIndex] = blasScratch.rangeInfos.data() + item.geometryOffset;
        }

        {
            BarrierBatchScope barrierBatch(*this);
            Vector<Buffer*, Alloc::ScratchArena> buildInputBuffers(scratchArena);
            buildInputBuffers.reserve(totalGeometries * 3u);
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

            for(const PreparedBlasBuild& item : preparedBuilds){
                for(usize localIndex = 0u; localIndex < item.numGeometries; ++localIndex){
                    const RayTracingGeometryDesc& geomDesc = item.geometries[localIndex];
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
        }
        if(m_commandRecordingFailed)
            return;

        if(chunkHasPriorBuild){
            auto reuseBarrier = VulkanDetail::MakeVkStruct<VkMemoryBarrier2>(VK_STRUCTURE_TYPE_MEMORY_BARRIER_2);
            reuseBarrier.srcStageMask = VK_PIPELINE_STAGE_2_ACCELERATION_STRUCTURE_BUILD_BIT_KHR;
            reuseBarrier.srcAccessMask = VK_ACCESS_2_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
            reuseBarrier.dstStageMask = VK_PIPELINE_STAGE_2_ACCELERATION_STRUCTURE_BUILD_BIT_KHR;
            reuseBarrier.dstAccessMask = VK_ACCESS_2_ACCELERATION_STRUCTURE_WRITE_BIT_KHR | VK_ACCESS_2_ACCELERATION_STRUCTURE_READ_BIT_KHR;

            executePipelineBarrier({ &reuseBarrier, 1u }, {}, {});
        }

        if(chunkHasOpacityMicromap){
            auto micromapBarrier = VulkanDetail::MakeVkStruct<VkMemoryBarrier2>(VK_STRUCTURE_TYPE_MEMORY_BARRIER_2);
            micromapBarrier.srcStageMask = VK_PIPELINE_STAGE_2_MICROMAP_BUILD_BIT_EXT;
            micromapBarrier.srcAccessMask = VK_ACCESS_2_MICROMAP_WRITE_BIT_EXT;
            micromapBarrier.dstStageMask = VK_PIPELINE_STAGE_2_ACCELERATION_STRUCTURE_BUILD_BIT_KHR;
            micromapBarrier.dstAccessMask = VK_ACCESS_2_MICROMAP_READ_BIT_EXT;

            executePipelineBarrier({ &micromapBarrier, 1u }, {}, {});
        }
        if(m_commandRecordingFailed)
            return;

        for(const PreparedBlasBuild& item : preparedBuilds){
            const Span<const AccelStructGeometryBuildSignature> itemSignatures(geometrySignatures.data() + item.geometryOffset, item.numGeometries);
            if(!m_currentCmdBuf->appendPendingAccelStructBuildCommit(*item.accelStruct, VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR, item.vkBuildFlags, itemSignatures)){
                rejectCommandRecording(s_BuildBottomLevelAccelStructOperation, VulkanDetail::s_RetainBuildSignatureFailedReason);
                return;
            }
        }
        m_context.deviceDispatch.vkCmdBuildAccelerationStructuresKHR(m_currentCmdBuf->m_cmdBuf, static_cast<u32>(buildInfos.size()), buildInfos.data(), rangeInfoPtrs.data());

        for(const PreparedBlasBuild& item : preparedBuilds){
            if(!m_stateTracker.isPermanentBuffer(*item.asBuffer))
                m_stateTracker.beginTrackingTransientBuffer(*item.asBuffer, ResourceStates::AccelStructWrite, s_EntireBuffer, false, true);

            for(usize localIndex = 0u; localIndex < item.numGeometries; ++localIndex){
                const RayTracingGeometryDesc& geomDesc = item.geometries[localIndex];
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

        chunkStart = chunkEnd;
    }
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

