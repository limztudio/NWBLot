// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "graph_upload_staging_pool.h"

#include <core/graphics/vulkan/backend.h>
#include <core/graphics/vulkan/arena_names.h>
#include <core/common/log.h>

#include <global/overflow.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_graph_upload_staging_pool{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


inline constexpr Name s_PendingQueueScratchArena("core/graphics/vulkan/graph_upload_staging_poll");


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


void GraphUploadStagingPool::OnCommandListAccepted(void* const context, const QueueSubmissionToken& submissionToken)noexcept{
    auto* const lease = static_cast<UploadStagingLease*>(context);
    if(!lease)
        return;

    UploadStagingLeaseHandle adopted(lease, UploadStagingLeaseHandle::deleter_type(&lease->m_objectArena), s_AdoptRef);
    if(GraphUploadStagingPool* const pool = lease->m_ownerPool.load(MemoryOrder::acquire)){
        NothrowScopedLock lock(pool->m_mutex);
        if(lease->m_ownerPool.load(MemoryOrder::relaxed) == pool && submissionToken.valid() && submissionToken.physicalQueueIndex < lease->m_submittedVersions.size()){
            u64& slot = lease->m_submittedVersions[submissionToken.physicalQueueIndex];
            if(submissionToken.value > slot)
                slot = submissionToken.value;
        }
    }
}

void GraphUploadStagingPool::OnCommandListDiscarded(void* const context)noexcept{
    auto* const lease = static_cast<UploadStagingLease*>(context);
    if(!lease)
        return;

    UploadStagingLeaseHandle adopted(lease, UploadStagingLeaseHandle::deleter_type(&lease->m_objectArena), s_AdoptRef);
}

Expected<u64> GraphUploadStagingPool::ComputeEffectiveAlignment(const Device& device, const u32 requestedAlignment)noexcept{
    if(requestedAlignment == 0u || (requestedAlignment & (requestedAlignment - 1u)) != 0u)
        return MakeUnexpected(Failure{});

    const u64 baseAlign = Max<u64>(
        static_cast<u64>(s_DefaultUploadSuballocationAlignment),
        Max<u64>(1u, device.getPhysicalDeviceLimits().optimalBufferCopyOffsetAlignment)
    );
    return CommonAlignmentChecked<u64>(baseAlign, static_cast<u64>(requestedAlignment));
}

Expected<u64> GraphUploadStagingPool::TrySuballocateFromChunkLocked(UploadStagingLease& chunk, const u64 byteSize, const u64 alignment)noexcept{
    const auto alignedOffset = AlignUpChecked<u64>(chunk.m_allocatedBytes, alignment);
    if(!alignedOffset || *alignedOffset > chunk.m_sizeBytes || byteSize > chunk.m_sizeBytes - *alignedOffset)
        return MakeUnexpected(Failure{});

    chunk.m_allocatedBytes = *alignedOffset + byteSize;
    return *alignedOffset;
}

GraphUploadStagingPool::GraphUploadStagingPool(Device& parent, const u64 defaultChunkSize, const u64 memoryLimit)noexcept
    : m_device(parent)
    , m_defaultChunkSize(defaultChunkSize)
    , m_memoryLimit(memoryLimit)
    , m_chunks(parent.m_context.objectArena)
{}

GraphUploadStagingPool::~GraphUploadStagingPool()noexcept{
    clear();
}

Expected<GpuUploadStagingSlice> GraphUploadStagingPool::allocateSlice(const u64 byteSize, const u32 alignment){
    if(byteSize == 0u || m_device.requiresRecreation())
        return MakeUnexpected(Failure{});

    const Expected<u64> effectiveAlignment = ComputeEffectiveAlignment(m_device, alignment);
    if(!effectiveAlignment)
        return MakeUnexpected(effectiveAlignment.error());

    UniqueLock<Futex> lock(m_mutex);
    if(m_activeChunk && m_activeChunk->m_allocatedBytes != 0u && m_activeChunk->getReferenceCount() == 1u && isChunkGpuIdleLocked(*m_activeChunk)){
        AtomicThreadFence(MemoryOrder::acquire);
        resetChunkForReuseLocked(*m_activeChunk);
    }

    if(m_activeChunk){
        const Expected<u64> offset = TrySuballocateFromChunkLocked(*m_activeChunk, byteSize, *effectiveAlignment);
        if(offset)
            return makeSliceLocked(*m_activeChunk, *offset, byteSize);
        m_activeChunk = nullptr;
    }

    Alloc::ScratchArena scratchArena(__hidden_graph_upload_staging_pool::s_PendingQueueScratchArena);
    Vector<u16, Alloc::ScratchArena> pendingQueues(scratchArena);
    UploadStagingLease* reusableChunk = nullptr;
    for(const UploadStagingLeaseHandle& chunk : m_chunks){
        if(!chunk || chunk->m_sizeBytes < byteSize || chunk->getReferenceCount() != 1u)
            continue;
        if(isChunkGpuIdleLocked(*chunk)){
            reusableChunk = chunk.get();
            break;
        }
        const usize queueCount = Min(chunk->m_submittedVersions.size(), m_device.m_physicalQueues.size());
        for(usize queueIndex = 0u; queueIndex < queueCount; ++queueIndex){
            const u64 submittedVersion = chunk->m_submittedVersions[queueIndex];
            if(submittedVersion == 0u || m_device.m_physicalQueues[queueIndex]->lastObservedFinishedID() >= submittedVersion)
                continue;
            const u16 idx = static_cast<u16>(queueIndex);
            b8 alreadyAdded = false;
            for(const u16 existing : pendingQueues){
                if(existing == idx){
                    alreadyAdded = true;
                    break;
                }
            }
            if(!alreadyAdded)
                pendingQueues.push_back(idx);
        }
    }

    if(!reusableChunk && !pendingQueues.empty()){
        lock.unlock();
        for(const u16 queueIndex : pendingQueues){
            if(queueIndex < m_device.m_physicalQueueInfos.size()){
                if(!m_device.queueGetCompletedInstance(m_device.m_physicalQueueInfos[queueIndex].id))
                    NWB_LOGGER_WARNING(FOUNDATION_TEXT("Vulkan: Failed to query completed instance for upload staging queue {}"), queueIndex);
            }
        }
        lock.lock();
        for(const UploadStagingLeaseHandle& chunk : m_chunks){
            if(!chunk || chunk->m_sizeBytes < byteSize || chunk->getReferenceCount() != 1u)
                continue;
            if(isChunkGpuIdleLocked(*chunk)){
                reusableChunk = chunk.get();
                break;
            }
        }
    }

    if(reusableChunk){
        AtomicThreadFence(MemoryOrder::acquire);
        resetChunkForReuseLocked(*reusableChunk);
        const Expected<u64> offset = TrySuballocateFromChunkLocked(*reusableChunk, byteSize, *effectiveAlignment);
        if(offset){
            m_activeChunk = reusableChunk;
            return makeSliceLocked(*reusableChunk, *offset, byteSize);
        }
    }

    lock.unlock();

    const u64 chunkSize = Max<u64>(byteSize, m_defaultChunkSize);
    BufferDesc bufferDesc;
    bufferDesc.byteSize = chunkSize;
    bufferDesc.cpuAccess = CpuAccessMode::Write;
    bufferDesc.queueSharing = ResourceQueueSharing::GraphicsAsyncComputeAndTransfer;
    bufferDesc.debugName = "GraphUploadStagingBuffer";

    Expected<BufferHandle> bufferResult = m_device.createBuffer(bufferDesc);
    if(!bufferResult || !*bufferResult)
        return MakeUnexpected(Failure{});

    Buffer& stagingBuffer = **bufferResult;
    if(!stagingBuffer.m_mappedMemory || !stagingBuffer.m_persistentlyMapped || stagingBuffer.m_requiresInvalidate){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Graph upload staging buffer must remain persistently mapped and host-coherent"));
        return MakeUnexpected(Failure{});
    }

    UploadStagingLease* const rawLease = NewArenaObject<UploadStagingLease>(
        m_device.m_context.objectArena,
        m_device.m_context.cpuScheduler,
        m_device.m_context.objectArena,
        Move(*bufferResult),
        this,
        chunkSize,
        m_device.m_physicalQueues.size(),
        m_device.getDeviceGeneration()
    );
    if(!rawLease)
        return MakeUnexpected(Failure{});
    UploadStagingLeaseHandle createdChunk(rawLease, UploadStagingLeaseHandle::deleter_type(&m_device.m_context.objectArena), s_AdoptRef);

    const Expected<u64> offset = TrySuballocateFromChunkLocked(*createdChunk, byteSize, *effectiveAlignment);
    if(!offset)
        return MakeUnexpected(offset.error());

    lock.lock();
    m_chunks.push_back(Move(createdChunk));
    UploadStagingLease& installedChunk = *m_chunks.back();
    m_activeChunk = &installedChunk;
    return makeSliceLocked(installedChunk, *offset, byteSize);
}

void GraphUploadStagingPool::collectCompletedChunks()noexcept{
    for(;;){
        UploadStagingLeaseHandle evictedChunk;
        {
            NothrowScopedLock lock(m_mutex);
            u64 totalBytes = 0u;
            for(const UploadStagingLeaseHandle& chunk : m_chunks){
                if(chunk)
                    totalBytes += chunk->m_sizeBytes;
            }
            if(totalBytes <= m_memoryLimit)
                return;

            for(usize idx = 0u; idx < m_chunks.size(); ++idx){
                UploadStagingLeaseHandle& chunk = m_chunks[idx];
                if(!chunk || chunk.get() == m_activeChunk || chunk->getReferenceCount() != 1u || !isChunkGpuIdleLocked(*chunk))
                    continue;
                AtomicThreadFence(MemoryOrder::acquire);
                chunk->m_ownerPool.store(nullptr, MemoryOrder::release);
                ++m_evictedChunkCount;
                evictedChunk = Move(chunk);
                if(idx + 1u < m_chunks.size())
                    m_chunks[idx] = Move(m_chunks.back());
                m_chunks.pop_back();
                break;
            }

            if(!evictedChunk && m_activeChunk && m_activeChunk->getReferenceCount() == 1u && isChunkGpuIdleLocked(*m_activeChunk)){
                for(usize idx = 0u; idx < m_chunks.size(); ++idx){
                    if(m_chunks[idx].get() != m_activeChunk)
                        continue;
                    AtomicThreadFence(MemoryOrder::acquire);
                    m_activeChunk->m_ownerPool.store(nullptr, MemoryOrder::release);
                    m_activeChunk = nullptr;
                    ++m_evictedChunkCount;
                    evictedChunk = Move(m_chunks[idx]);
                    if(idx + 1u < m_chunks.size())
                        m_chunks[idx] = Move(m_chunks.back());
                    m_chunks.pop_back();
                    break;
                }
            }
        }
        if(!evictedChunk)
            return;
    }
}

void GraphUploadStagingPool::clear()noexcept{
    GraphicsVector<UploadStagingLeaseHandle> releasedChunks(m_device.m_context.objectArena);
    {
        NothrowScopedLock lock(m_mutex);
        m_activeChunk = nullptr;
        for(const UploadStagingLeaseHandle& chunk : m_chunks){
            if(chunk)
                chunk->m_ownerPool.store(nullptr, MemoryOrder::release);
        }
        releasedChunks.swap(m_chunks);
    }
}

GpuUploadStagingPoolStatistics GraphUploadStagingPool::statistics()const noexcept{
    NothrowScopedLock lock(m_mutex);
    u64 totalAllocatedBytes = 0u;
    for(const UploadStagingLeaseHandle& chunk : m_chunks){
        if(chunk)
            totalAllocatedBytes += chunk->m_sizeBytes;
    }
    const u64 totalChunkCount = static_cast<u64>(m_chunks.size());
    return GpuUploadStagingPoolStatistics{
        .totalChunkCount = totalChunkCount,
        .retiredChunkCount = m_activeChunk && totalChunkCount != 0u ? totalChunkCount - 1u : totalChunkCount,
        .totalAllocatedBytes = totalAllocatedBytes,
        .totalSliceCount = m_totalSliceCount,
        .recycledChunkCount = m_recycledChunkCount,
        .evictedChunkCount = m_evictedChunkCount,
    };
}

b8 GraphUploadStagingPool::isChunkGpuIdleLocked(const UploadStagingLease& chunk)const noexcept{
    const usize queueCount = Min(chunk.m_submittedVersions.size(), m_device.m_physicalQueues.size());
    for(usize queueIndex = 0u; queueIndex < queueCount; ++queueIndex){
        const u64 submittedVersion = chunk.m_submittedVersions[queueIndex];
        if(submittedVersion != 0u && m_device.m_physicalQueues[queueIndex]->lastObservedFinishedID() < submittedVersion)
            return false;
    }
    return true;
}

void GraphUploadStagingPool::resetChunkForReuseLocked(UploadStagingLease& chunk)noexcept{
    chunk.m_allocatedBytes = 0u;
    for(u64& version : chunk.m_submittedVersions)
        version = 0u;
    ++m_recycledChunkCount;
}

GpuUploadStagingSlice GraphUploadStagingPool::makeSliceLocked(UploadStagingLease& chunk, const u64 offsetBytes, const u64 byteSize)noexcept{
    ++m_totalSliceCount;
    Buffer* const buffer = chunk.m_buffer.get();
    void* const cpuAddress = (buffer && buffer->m_mappedMemory) ? static_cast<u8*>(buffer->m_mappedMemory) + offsetBytes : nullptr;
    return GpuUploadStagingSlice{
        .lease = UploadStagingLeaseHandle(&chunk, UploadStagingLeaseHandle::deleter_type(&chunk.m_objectArena)),
        .buffer = buffer,
        .cpuAddress = cpuAddress,
        .offsetBytes = offsetBytes,
        .sizeBytes = byteSize,
        .deviceGeneration = chunk.m_deviceGeneration,
    };
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


Expected<GpuUploadStagingSlice> Device::allocateUploadStagingSlice(const u64 byteSize, const u32 alignment){
    return m_graphUploadStagingPool.allocateSlice(byteSize, alignment);
}

GpuUploadStagingPoolStatistics Device::getGraphUploadStagingStatistics()const noexcept{
    return m_graphUploadStagingPool.statistics();
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

