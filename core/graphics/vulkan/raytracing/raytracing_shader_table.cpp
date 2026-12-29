// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "raytracing_internal.h"

#include <core/common/log.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace VulkanDetail{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


Expected<u64> ComputeShaderTableByteSize(const u32 recordCount, const u32 handleSizeAligned, TStringView operation){
    if(recordCount == 0u || handleSizeAligned == 0u){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to {}: shader table record count or stride is invalid"), operation);
        return MakeUnexpected(Failure{});
    }

    return static_cast<u64>(recordCount) * static_cast<u64>(handleSizeAligned);
}

Expected<u64> ComputeShaderTableAllocationByteSize(const u64 recordByteSize, const u32 baseAlignment)noexcept{
    if(recordByteSize == 0u || baseAlignment == 0u || (baseAlignment & (baseAlignment - 1u)) != 0u)
        return MakeUnexpected(Failure{});

    const u64 alignmentPadding = static_cast<u64>(baseAlignment) - 1u;
    if(recordByteSize > Limit<u64>::s_Max - alignmentPadding)
        return MakeUnexpected(Failure{});

    return recordByteSize + alignmentPadding;
}

Expected<u64> ComputeShaderTableAlignedOffset(const u64 deviceAddress, const u64 allocationByteSize, const u64 recordByteSize, const u32 baseAlignment)noexcept{
    if(deviceAddress == 0u || allocationByteSize == 0u || recordByteSize == 0u || baseAlignment == 0u || (baseAlignment & (baseAlignment - 1u)) != 0u)
        return MakeUnexpected(Failure{});

    const auto alignedAddress = AlignUpChecked<u64>(deviceAddress, static_cast<u64>(baseAlignment));
    if(!alignedAddress)
        return MakeUnexpected(Failure{});
    FOUNDATION_ASSERT(*alignedAddress >= deviceAddress);

    const u64 offset = *alignedAddress - deviceAddress;
    if(offset > allocationByteSize || recordByteSize > allocationByteSize - offset)
        return MakeUnexpected(Failure{});

    return offset;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


Expected<RayTracingShaderTableHandle> RayTracingPipeline::createShaderTable(){
    auto* sbt = NewArenaObject<ShaderTable>(m_context.objectArena, m_context, m_device);
    if(!sbt){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to create shader table: object allocation failed"));
        return MakeUnexpected(Failure{});
    }
    sbt->m_pipeline = Handle<RayTracingPipeline>(this, Handle<RayTracingPipeline>::deleter_type(&m_context.objectArena));
    return RayTracingShaderTableHandle(sbt, RayTracingShaderTableHandle::deleter_type(&m_context.objectArena), s_AdoptRef);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


ShaderTable::ShaderTable(const VulkanContext& context, Device& device)noexcept
    : RefCounter<GraphicsResource>(context.cpuScheduler)
    , m_missRecords(context.objectArena)
    , m_hitRecords(context.objectArena)
    , m_callableRecords(context.objectArena)
    , m_context(context)
    , m_device(device)
{}

ShaderTable::~ShaderTable()noexcept{}

b8 ShaderTable::setRayGenerationShader(const AStringView exportName, const Span<const u8> recordData){
    constexpr TStringView s_OperationName = FOUNDATION_TEXT("set ray generation shader");
    constexpr TStringView s_RecordName = FOUNDATION_TEXT("ray generation");
    if(recordData.size() > Limit<u32>::s_Max){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to set ray generation shader: inline record data exceeds u32 range"));
        return false;
    }
    ScopedLock lock(m_mutex);

    const auto preflight = preflightShaderRecord(exportName, ShaderTableRecordKind::RayGeneration, 1u, static_cast<u32>(recordData.size()), s_OperationName, s_RecordName);
    if(!preflight)
        return false;
    auto allocation = allocateSBTBuffer(*preflight, s_OperationName, s_RecordName);
    if(!allocation)
        return false;
    BufferHandle& newBuffer = allocation->buffer;
    const u64 newOffset = allocation->offset;

    const Expected<void*> mapped = m_device.mapBuffer(*newBuffer, CpuAccessMode::Write);
    if(!mapped){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to set ray generation shader: failed to map new SBT buffer"));
        return false;
    }

    const auto recordBytes = MakeNotNull(static_cast<u8*>(*mapped) + static_cast<usize>(newOffset));
    FOUNDATION_MEMSET(recordBytes.get(), 0, static_cast<usize>(preflight->recordByteSize));
    const auto handle = MakeNotNull(m_pipeline->m_shaderGroupHandles.data() + preflight->handleOffset);
    FOUNDATION_MEMCPY(recordBytes.get(), preflight->recordStride, handle.get(), preflight->handleSize);
    if(!recordData.empty())
        FOUNDATION_MEMCPY(recordBytes.get() + preflight->handleSize, preflight->recordStride - preflight->handleSize, recordData.data(), recordData.size());
    m_device.unmapBuffer(*newBuffer);

    m_raygenBuffer = Move(newBuffer);
    m_raygenOffset = newOffset;
    m_raygenStride = preflight->recordStride;
    return true;
}

Expected<u32> ShaderTable::addMissShader(const AStringView exportName, const Span<const u8> recordData){
    ScopedLock lock(m_mutex);
    return appendShaderRecord(exportName, recordData, ShaderTableRecordKind::Miss, FOUNDATION_TEXT("add miss shader"), FOUNDATION_TEXT("miss"), FOUNDATION_TEXT("miss shader"), m_missRecords, m_missBuffer, m_missOffset, m_missStride, m_missCount);
}

Expected<u32> ShaderTable::addHitGroup(const AStringView exportName, const Span<const u8> recordData){
    ScopedLock lock(m_mutex);
    return appendShaderRecord(exportName, recordData, ShaderTableRecordKind::HitGroup, FOUNDATION_TEXT("add hit group"), FOUNDATION_TEXT("hit"), FOUNDATION_TEXT("hit group"), m_hitRecords, m_hitBuffer, m_hitOffset, m_hitStride, m_hitCount);
}

Expected<u32> ShaderTable::addCallableShader(const AStringView exportName, const Span<const u8> recordData){
    ScopedLock lock(m_mutex);
    return appendShaderRecord(exportName, recordData, ShaderTableRecordKind::Callable, FOUNDATION_TEXT("add callable shader"), FOUNDATION_TEXT("callable"), FOUNDATION_TEXT("callable shader"), m_callableRecords, m_callableBuffer, m_callableOffset, m_callableStride, m_callableCount);
}

void ShaderTable::clearMissShaders()noexcept{
    NothrowScopedLock lock(m_mutex);
    m_missBuffer.reset();
    m_missRecords.clear();
    m_missOffset = 0u;
    m_missStride = 0u;
    m_missCount = 0u;
}

void ShaderTable::clearHitShaders()noexcept{
    NothrowScopedLock lock(m_mutex);
    m_hitBuffer.reset();
    m_hitRecords.clear();
    m_hitOffset = 0u;
    m_hitStride = 0u;
    m_hitCount = 0u;
}

void ShaderTable::clearCallableShaders()noexcept{
    NothrowScopedLock lock(m_mutex);
    m_callableBuffer.reset();
    m_callableRecords.clear();
    m_callableOffset = 0u;
    m_callableStride = 0u;
    m_callableCount = 0u;
}

Object ShaderTable::getNativeHandle(const ObjectType objectType)noexcept{
    NothrowScopedLock lock(m_mutex);
    if(objectType == ObjectTypes::s_Buffer && m_raygenBuffer)
        return Object(m_raygenBuffer->m_buffer);
    return Object(nullptr);
}

ShaderTable::DispatchSnapshot ShaderTable::captureDispatchSnapshot()const noexcept{
    DispatchSnapshot snapshot;

    NothrowScopedLock lock(m_mutex);
    snapshot.pipeline = m_pipeline;

    snapshot.rayGeneration.buffer = m_raygenBuffer;
    snapshot.rayGeneration.offset = m_raygenOffset;
    snapshot.rayGeneration.recordCount = m_raygenBuffer ? 1u : 0u;
    snapshot.rayGeneration.recordStride = m_raygenStride;
    snapshot.rayGeneration.selectedGroupCount = m_raygenBuffer ? 1u : 0u;

    snapshot.miss.buffer = m_missBuffer;
    snapshot.miss.offset = m_missOffset;
    snapshot.miss.recordCount = m_missCount;
    snapshot.miss.recordStride = m_missStride;
    snapshot.miss.selectedGroupCount = m_missRecords.size();

    snapshot.hit.buffer = m_hitBuffer;
    snapshot.hit.offset = m_hitOffset;
    snapshot.hit.recordCount = m_hitCount;
    snapshot.hit.recordStride = m_hitStride;
    snapshot.hit.selectedGroupCount = m_hitRecords.size();

    snapshot.callable.buffer = m_callableBuffer;
    snapshot.callable.offset = m_callableOffset;
    snapshot.callable.recordCount = m_callableCount;
    snapshot.callable.recordStride = m_callableStride;
    snapshot.callable.selectedGroupCount = m_callableRecords.size();

    return snapshot;
}

Expected<u32> ShaderTable::findGroupIndex(const AStringView exportName, const ShaderTableRecordKind::Enum expectedKind, TStringView operationName, TStringView exportKind)const{
    if(exportName.empty()){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to {}: {} export name is empty"), operationName, exportKind);
        return MakeUnexpected(Failure{});
    }
    FOUNDATION_ASSERT(m_pipeline);

    u32 groupIndex = 0u;
    u32 matchingKindCount = 0u;
    b8 foundDifferentKind = false;
    for(const ShaderTableGroupMetadata& metadata : m_pipeline->m_shaderGroups){
        if(AStringView(metadata.exportName) != exportName)
            continue;
        if(metadata.kind != expectedKind){
            foundDifferentKind = true;
            continue;
        }

        groupIndex = metadata.groupIndex;
        ++matchingKindCount;
    }

    if(matchingKindCount > 1u){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to {}: {} export is ambiguous within its shader table record kind"), operationName, exportKind);
        return MakeUnexpected(Failure{});
    }
    if(matchingKindCount == 1u)
        return groupIndex;
    if(foundDifferentKind){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to {}: export exists with a different shader table record kind than {}"), operationName, exportKind);
        return MakeUnexpected(Failure{});
    }

    NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to {}: {} export was not captured when the pipeline was created"), operationName, exportKind);
    return MakeUnexpected(Failure{});
}

Expected<ShaderTable::ShaderRecordPreflight> ShaderTable::preflightShaderRecord(
    const AStringView exportName,
    const ShaderTableRecordKind::Enum expectedKind,
    const u32 recordCount,
    const u32 maxInlineDataBytes,
    TStringView operationName,
    TStringView exportKind
)const{
    const auto groupIndex = findGroupIndex(exportName, expectedKind, operationName, exportKind);
    if(!groupIndex)
        return MakeUnexpected(Failure{});
    const auto handleLayout = VulkanDetail::ComputeRayTracingHandleLayout(m_context, operationName);
    if(!handleLayout)
        return MakeUnexpected(Failure{});
    if(maxInlineDataBytes > Limit<u32>::s_Max - handleLayout->handleSize){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to {}: inline SBT record data size overflows"), operationName);
        return MakeUnexpected(Failure{});
    }
    const auto recordStride = AlignUpChecked<u32>(handleLayout->handleSize + maxInlineDataBytes, handleLayout->handleAlignment);
    if(!recordStride || *recordStride == 0u){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to {}: shader table record stride alignment overflows"), operationName);
        return MakeUnexpected(Failure{});
    }
    ShaderRecordPreflight preflight;
    preflight.groupIndex = *groupIndex;
    preflight.handleSize = handleLayout->handleSize;
    preflight.handleSizeAligned = handleLayout->handleSizeAligned;
    preflight.recordStride = Max<u32>(handleLayout->handleSizeAligned, *recordStride);
    preflight.baseAlignment = handleLayout->baseAlignment;
    const u32 maxShaderGroupStride = m_context.rayTracingPipelineProperties.maxShaderGroupStride;
    if(maxShaderGroupStride == 0u || preflight.recordStride > maxShaderGroupStride){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to {}: shader table stride exceeds the device limit"), operationName);
        return MakeUnexpected(Failure{});
    }
    const auto recordByteSize = VulkanDetail::ComputeShaderTableByteSize(recordCount, preflight.recordStride, operationName);
    if(!recordByteSize)
        return MakeUnexpected(Failure{});
    preflight.recordByteSize = *recordByteSize;
    const auto allocationByteSize = VulkanDetail::ComputeShaderTableAllocationByteSize(preflight.recordByteSize, preflight.baseAlignment);
    if(!allocationByteSize){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to {}: aligned shader table allocation size overflows"), operationName);
        return MakeUnexpected(Failure{});
    }
    preflight.allocationByteSize = *allocationByteSize;
    if(preflight.recordByteSize > Limit<usize>::s_Max || preflight.allocationByteSize > Limit<usize>::s_Max){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to {}: shader table byte size exceeds host address range"), operationName);
        return MakeUnexpected(Failure{});
    }
    FOUNDATION_ASSERT(preflight.groupIndex < m_pipeline->m_shaderGroups.size() && m_pipeline->m_shaderGroups[preflight.groupIndex].groupIndex == preflight.groupIndex && m_pipeline->m_shaderGroups[preflight.groupIndex].kind == expectedKind);
    FOUNDATION_ASSERT(static_cast<usize>(preflight.groupIndex) <= Limit<usize>::s_Max / static_cast<usize>(preflight.handleSize));

    preflight.handleOffset = static_cast<usize>(preflight.groupIndex) * static_cast<usize>(preflight.handleSize);
    FOUNDATION_ASSERT(preflight.handleOffset <= m_pipeline->m_shaderGroupHandles.size() && static_cast<usize>(preflight.handleSize) <= m_pipeline->m_shaderGroupHandles.size() - preflight.handleOffset);
    return preflight;
}

Expected<ShaderTable::ShaderTableAllocation> ShaderTable::allocateSBTBuffer(const ShaderRecordPreflight& preflight, TStringView operationName, TStringView recordName){
    BufferDesc bufferDesc;
    bufferDesc.byteSize = preflight.allocationByteSize;
    bufferDesc.debugName = "SBT_Buffer";
    bufferDesc.isShaderBindingTable = true;
    bufferDesc.cpuAccess = CpuAccessMode::Write;
    bufferDesc.queueSharing = ResourceQueueSharing::GraphicsAndAsyncCompute;

    auto newBufferResult = m_device.createBuffer(bufferDesc);
    if(!newBufferResult){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to {}: failed to allocate {} SBT buffer"), operationName, recordName);
        return MakeUnexpected(Failure{});
    }
    BufferHandle newBuffer = Move(*newBufferResult);
    if(!m_device.isBufferReadyForGpuUse(newBuffer.get(), VK_BUFFER_USAGE_SHADER_BINDING_TABLE_BIT_KHR | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT)){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to {}: new {} SBT buffer is not ready for GPU use"), operationName, recordName);
        return MakeUnexpected(Failure{});
    }
    const BufferDesc& createdDesc = newBuffer->getCreationDescription();
    FOUNDATION_ASSERT(createdDesc.isShaderBindingTable && createdDesc.cpuAccess == CpuAccessMode::Write && createdDesc.byteSize == preflight.allocationByteSize);

    const auto alignedOffset = VulkanDetail::ComputeShaderTableAlignedOffset(newBuffer->getGpuVirtualAddress(), createdDesc.byteSize, preflight.recordByteSize, preflight.baseAlignment);
    if(!alignedOffset){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to {}: new {} SBT buffer address or aligned range is invalid"), operationName, recordName);
        return MakeUnexpected(Failure{});
    }
    FOUNDATION_ASSERT(*alignedOffset <= Limit<usize>::s_Max);

    return ShaderTableAllocation{ Move(newBuffer), *alignedOffset };
}

Expected<u32> ShaderTable::appendShaderRecord(
    const AStringView exportName,
    const Span<const u8> recordData,
    const ShaderTableRecordKind::Enum expectedKind,
    TStringView operationName,
    TStringView recordName,
    TStringView exportKind,
    GraphicsVector<ShaderTableRecordEntry>& records,
    BufferHandle& buffer,
    u64& offset,
    u32& stride,
    u32& count
){
    if(count == Limit<u32>::s_Max){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to {}: shader table record count exceeds u32 range"), operationName);
        return MakeUnexpected(Failure{});
    }
    if(recordData.size() > Limit<u32>::s_Max){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to {}: inline record data exceeds u32 range"), operationName);
        return MakeUnexpected(Failure{});
    }
    FOUNDATION_ASSERT(records.size() == count);
    FOUNDATION_ASSERT((count == 0u && !buffer && offset == 0u) || (count != 0u && buffer));

    u32 maxInlineBytes = static_cast<u32>(recordData.size());
    for(const ShaderTableRecordEntry& entry : records){
        if(entry.inlineData.size() > maxInlineBytes)
            maxInlineBytes = static_cast<u32>(entry.inlineData.size());
    }

    const u32 recordIndex = count;
    const u32 newCount = recordIndex + 1u;
    const auto preflight = preflightShaderRecord(exportName, expectedKind, newCount, maxInlineBytes, operationName, exportKind);
    if(!preflight)
        return MakeUnexpected(Failure{});

    GraphicsVector<ShaderTableRecordEntry> candidateRecords(m_context.objectArena);
    candidateRecords.reserve(newCount);
    for(const ShaderTableRecordEntry& entry : records){
        const u32 groupIndex = entry.groupIndex;
        FOUNDATION_ASSERT(
            groupIndex < m_pipeline->m_shaderGroups.size()
            && m_pipeline->m_shaderGroups[groupIndex].groupIndex == groupIndex
            && m_pipeline->m_shaderGroups[groupIndex].kind == expectedKind
            && static_cast<usize>(groupIndex) <= Limit<usize>::s_Max / static_cast<usize>(preflight->handleSize)
        );
        FOUNDATION_ASSERT(
            static_cast<usize>(preflight->handleSize) <= m_pipeline->m_shaderGroupHandles.size()
            && static_cast<usize>(groupIndex) * static_cast<usize>(preflight->handleSize) <= m_pipeline->m_shaderGroupHandles.size() - static_cast<usize>(preflight->handleSize)
        );
        ShaderTableRecordEntry copyEntry(m_context.objectArena);
        copyEntry.groupIndex = groupIndex;
        if(!entry.inlineData.empty()){
            copyEntry.inlineData.resize(entry.inlineData.size());
            FOUNDATION_MEMCPY(copyEntry.inlineData.data(), copyEntry.inlineData.size(), entry.inlineData.data(), entry.inlineData.size());
        }
        candidateRecords.push_back(Move(copyEntry));
    }
    ShaderTableRecordEntry newEntry(m_context.objectArena);
    newEntry.groupIndex = preflight->groupIndex;
    if(!recordData.empty()){
        newEntry.inlineData.resize(recordData.size());
        FOUNDATION_MEMCPY(newEntry.inlineData.data(), newEntry.inlineData.size(), recordData.data(), recordData.size());
    }
    candidateRecords.push_back(Move(newEntry));

    auto allocation = allocateSBTBuffer(*preflight, operationName, recordName);
    if(!allocation)
        return MakeUnexpected(Failure{});
    BufferHandle& newBuffer = allocation->buffer;
    const u64 newOffset = allocation->offset;

    const Expected<void*> newMapped = m_device.mapBuffer(*newBuffer, CpuAccessMode::Write);
    if(!newMapped){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to {}: failed to map new {} SBT buffer"), operationName, recordName);
        return MakeUnexpected(Failure{});
    }

    const auto newRecordBytes = MakeNotNull(static_cast<u8*>(*newMapped) + static_cast<usize>(newOffset));
    FOUNDATION_MEMSET(newRecordBytes.get(), 0, static_cast<usize>(preflight->recordByteSize));
    usize recordOffset = 0u;
    for(const ShaderTableRecordEntry& rec : candidateRecords){
        const usize handleOffset = static_cast<usize>(rec.groupIndex) * static_cast<usize>(preflight->handleSize);
        const auto handle = MakeNotNull(m_pipeline->m_shaderGroupHandles.data() + handleOffset);
        FOUNDATION_MEMCPY(newRecordBytes.get() + recordOffset, preflight->recordStride, handle.get(), preflight->handleSize);
        if(!rec.inlineData.empty())
            FOUNDATION_MEMCPY(newRecordBytes.get() + recordOffset + preflight->handleSize, preflight->recordStride - preflight->handleSize, rec.inlineData.data(), rec.inlineData.size());
        recordOffset += preflight->recordStride;
    }
    m_device.unmapBuffer(*newBuffer);

    records = Move(candidateRecords);
    buffer = Move(newBuffer);
    offset = newOffset;
    stride = preflight->recordStride;
    count = newCount;
    return recordIndex;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

