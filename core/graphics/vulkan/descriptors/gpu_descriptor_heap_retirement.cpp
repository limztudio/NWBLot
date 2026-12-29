// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include <core/graphics/vulkan/backend.h>
#include <core/graphics/vulkan/arena_names.h>

#include <core/common/log.h>
#include <core/graphics/rhi/queue_sharing.h>

#include <global/scope_exit.h>
#include <global/termination.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


void GpuDescriptorHeap::collectRetired(){
    if(!m_hasPendingRetirementWork.load(MemoryOrder::acquire))
        return;

    struct QueueCompletion{
        GpuPhysicalQueueId queue;
        u64 value = 0u;
    };
    Alloc::ScratchArena scratchArena(VulkanArenaScope::s_DescriptorBindingArena);
    Vector<QueueCompletion, Alloc::ScratchArena> completions(scratchArena);

    {
        ScopedLock lock(m_mutex);
        if(m_heapUses.empty() && m_retiredCount == 0u){
            m_hasPendingRetirementWork.store(false, MemoryOrder::release);
            return;
        }
        completions.reserve(m_heapUses.size());
        for(const HeapUse& heapUse : m_heapUses){
            const QueueSubmissionToken& token = heapUse.submissionToken;
            if(!token.valid() || !token.hasPhysicalQueueIdentity())
                continue;

            const GpuPhysicalQueueId queue{ .index = token.physicalQueueIndex, .deviceGeneration = token.deviceGeneration };
            b8 alreadyTracked = false;
            for(const QueueCompletion& completion : completions){
                if(completion.queue == queue){
                    alreadyTracked = true;
                    break;
                }
            }
            if(!alreadyTracked)
                completions.push_back(QueueCompletion{ .queue = queue, .value = 0u, });
        }
    }

    for(QueueCompletion& completion : completions){
        const Expected<u64> completedValue = m_device.queueGetCompletedInstance(completion.queue);
        if(completedValue)
            completion.value = *completedValue;
    }

    ScopedLock lock(m_mutex);
    const auto heapUseComplete = [&](const HeapUse& heapUse)noexcept -> b8 {
        const QueueSubmissionToken& token = heapUse.submissionToken;
        if(!token.valid())
            return heapUse.commandBuffer == nullptr;

        if(!token.hasPhysicalQueueIdentity())
            return false;

        const GpuPhysicalQueueId queue{ .index = token.physicalQueueIndex, .deviceGeneration = token.deviceGeneration };
        for(const QueueCompletion& completion : completions){
            if(completion.queue == queue)
                return completion.value >= token.value;
        }
        return false;
    };

    usize completedHeapUsePrefix = 0u;
    u64 firstIncompleteHeapUseID = 0u;
    b8 hasIncompleteHeapUse = false;
    usize keptRetired = 0u;
    for(usize retiredIndex = 0u; retiredIndex < m_retiredCount; ++retiredIndex){
        const RetiredSlot& retired = m_retired[retiredIndex];
        while(!hasIncompleteHeapUse && completedHeapUsePrefix < m_heapUses.size()){
            const HeapUse& heapUse = m_heapUses[completedHeapUsePrefix];
            if(heapUse.id > retired.lastRequiredHeapUseID)
                break;
            if(!heapUseComplete(heapUse)){
                firstIncompleteHeapUseID = heapUse.id;
                hasIncompleteHeapUse = true;
                break;
            }
            ++completedHeapUsePrefix;
        }
        const b8 canRetire = !hasIncompleteHeapUse || firstIncompleteHeapUseID > retired.lastRequiredHeapUseID;

        if(canRetire){
            SlotAllocator& allocator = allocatorForClass(retired.handle.descriptorClass());
            const u32 slot = retired.handle.slot();
            if(
                slot < allocator.slotStates.size()
                && slot < allocator.allocatedClasses.size()
                && allocator.slotStates[slot] == SlotState::Retired
                && allocator.allocatedClasses[slot] == static_cast<u8>(retired.handle.descriptorClass())
                && allocator.freeCount < allocator.freeList.size()
            ){
                releaseRetainedDescriptorResource(retired.handle);
                allocator.slotStates[slot] = SlotState::Free;
                allocator.allocatedClasses[slot] = static_cast<u8>(GpuDescriptorClass::kCount);
                allocator.freeList[allocator.freeCount] = retired.handle.slot();
                ++allocator.freeCount;
            }
            else{
                TerminateInvariant();
            }
        }
        else{
            m_retired[keptRetired] = retired;
            ++keptRetired;
        }
    }
    m_retiredCount = keptRetired;

    usize keptHeapUses = 0u;
    for(usize heapUseIndex = 0u; heapUseIndex < m_heapUses.size(); ++heapUseIndex){
        const HeapUse& heapUse = m_heapUses[heapUseIndex];
        if(heapUseComplete(heapUse))
            continue;

        m_heapUses[keptHeapUses] = heapUse;
        ++keptHeapUses;
    }
    m_heapUses.resize(keptHeapUses);
    m_hasPendingRetirementWork.store(!m_heapUses.empty() || m_retiredCount != 0u, MemoryOrder::release);
}

b8 GpuDescriptorHeap::isResourceAdmittedToActiveUsesLocked(const ResourceQueueAdmissionSnapshot& admission)const noexcept{
    for(const HeapUse& heapUse : m_heapUses){
        if(!heapUse.commandBuffer)
            continue;

        const GpuPhysicalQueueInfo* const queueInfo = m_device.getPhysicalQueueInfo(heapUse.physicalQueue);
        if(!queueInfo || !ResourceQueueAdmissionAdmitsQueue(admission, *queueInfo))
            return false;
    }
    return true;
}

b8 GpuDescriptorHeap::retainedResourcesReadyForQueueLocked(const GpuPhysicalQueueInfo& queue)const noexcept{
    for(const GpuDescriptorHandle handle : m_dynamicReadinessSlots){
        const u32 slot = handle.slot();
        if(handle.descriptorClass() == GpuDescriptorClass::AccelStruct){
            const RayTracingAccelStructHandle& retainedAccelStruct = m_accelStructResources[slot];
            if(!retainedAccelStruct)
                continue;

            Buffer* const backingBuffer = retainedAccelStruct->getBackingBuffer();
            if(!m_device.isAccelStructReadyForGpuUse(retainedAccelStruct.get()) || !backingBuffer || !ResourceQueueAdmissionAdmitsQueue(backingBuffer->getQueueAdmissionSnapshot(), queue))
                return false;
            continue;
        }

        const BufferHandle& retainedBuffer = m_resourceDescriptorBuffers[slot];
        if(retainedBuffer && (!m_device.isBufferReadyForGpuUse(retainedBuffer.get()) || !ResourceQueueAdmissionAdmitsQueue(retainedBuffer->getQueueAdmissionSnapshot(), queue)))
            return false;

        const TextureHandle& retainedTexture = m_resourceDescriptorTextures[slot];
        if(retainedTexture && (!m_device.isTextureReadyForGpuUse(retainedTexture.get()) || !ResourceQueueAdmissionAdmitsQueue(retainedTexture->getQueueAdmissionSnapshot(), queue)))
            return false;
    }

    const u64 queueBit = queue.id.valid() && queue.id.index < 64u ? (1ull << queue.id.index) : 0u;
    if(!m_concurrentAdmissionSlots.empty() && (queueBit == 0u || (m_verifiedConcurrentQueueMask.load(MemoryOrder::relaxed) & queueBit) == 0u)){
        for(const GpuDescriptorHandle handle : m_concurrentAdmissionSlots){
            const u32 slot = handle.slot();
            if(handle.descriptorClass() == GpuDescriptorClass::AccelStruct){
                const RayTracingAccelStructHandle& retainedAccelStruct = m_accelStructResources[slot];
                if(!retainedAccelStruct)
                    continue;

                Buffer* const backingBuffer = retainedAccelStruct->getBackingBuffer();
                if(!backingBuffer || !ResourceQueueAdmissionAdmitsQueue(backingBuffer->getQueueAdmissionSnapshot(), queue))
                    return false;
                continue;
            }

            const BufferHandle& retainedBuffer = m_resourceDescriptorBuffers[slot];
            if(retainedBuffer && !ResourceQueueAdmissionAdmitsQueue(retainedBuffer->getQueueAdmissionSnapshot(), queue))
                return false;

            const TextureHandle& retainedTexture = m_resourceDescriptorTextures[slot];
            if(retainedTexture && !ResourceQueueAdmissionAdmitsQueue(retainedTexture->getQueueAdmissionSnapshot(), queue))
                return false;
        }
    }
    if(queueBit != 0u)
        m_verifiedConcurrentQueueMask.fetch_or(queueBit, MemoryOrder::release);

    return true;
}

b8 GpuDescriptorHeap::retainedResourcesReadyForQueue(const GpuPhysicalQueueId& queue)const noexcept{
    const u64 queueBit = queue.valid() && queue.index < 64u ? (1ull << queue.index) : 0u;
    if(queueBit != 0u && m_initialized.load(MemoryOrder::acquire) && !m_hasDynamicReadinessSlots.load(MemoryOrder::acquire) && (m_verifiedConcurrentQueueMask.load(MemoryOrder::acquire) & queueBit) != 0u)
        return m_device.getPhysicalQueueInfo(queue) != nullptr;

    const GpuPhysicalQueueInfo* const queueInfo = m_device.getPhysicalQueueInfo(queue);
    if(!queueInfo)
        return false;

    NothrowScopedLock lock(m_mutex);
    return m_initialized.load(MemoryOrder::relaxed) && retainedResourcesReadyForQueueLocked(*queueInfo);
}

b8 GpuDescriptorHeap::trackCommandBufferUseLocked(TrackedCommandBuffer& commandBuffer, const GpuPhysicalQueueId& physicalQueue){
    if(!m_initialized.load(MemoryOrder::relaxed) || !m_device.getPhysicalQueueInfo(physicalQueue))
        return false;

    for(const auto trackedHeap : commandBuffer.m_referencedDescriptorHeaps){
        if(trackedHeap.get() != this)
            continue;

        return commandBuffer.m_trackedDescriptorHeapQueue == physicalQueue;
    }
    if(m_lastHeapUseID == UINT64_MAX)
        return false;

    commandBuffer.m_referencedDescriptorHeaps.push_back(MakeNotNull(this));
    ScopeExit rollbackHeapReference([&commandBuffer]()noexcept{ commandBuffer.m_referencedDescriptorHeaps.pop_back(); });
    m_heapUses.push_back(HeapUse{ .commandBuffer = &commandBuffer, .submissionToken = {}, .id = ++m_lastHeapUseID, .physicalQueue = physicalQueue, });
    m_hasPendingRetirementWork.store(true, MemoryOrder::release);
    commandBuffer.m_trackedDescriptorHeapQueue = physicalQueue;
    commandBuffer.m_trackedDescriptorHeapUseID = m_lastHeapUseID;
    commandBuffer.m_trackedDescriptorHeapUseIndexHint = m_heapUses.size() - 1u;
    rollbackHeapReference.release();
    return true;
}

Expected<usize> GpuDescriptorHeap::validateCommandBufferUseSubmissionLocked(TrackedCommandBuffer& commandBuffer, const QueueSubmissionToken& submissionToken){
    if(!submissionToken.valid() || !m_device.matchesPhysicalQueueIdentity(GpuPhysicalQueueId{ .index = submissionToken.physicalQueueIndex, .deviceGeneration = submissionToken.deviceGeneration })){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: GpuDescriptorHeap received an invalid physical command-buffer submission token."));
        return MakeUnexpected(Failure{});
    }

    const usize hint = commandBuffer.m_trackedDescriptorHeapUseIndexHint;
    if(hint < m_heapUses.size()){
        const HeapUse& hintUse = m_heapUses[hint];
        if(hintUse.id == commandBuffer.m_trackedDescriptorHeapUseID && hintUse.commandBuffer == &commandBuffer && !hintUse.submissionToken.valid()){
            if(!submissionToken.matchesPhysicalQueue(hintUse.physicalQueue.index, hintUse.physicalQueue.deviceGeneration)){
                NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: GpuDescriptorHeap command-buffer submission changed its exact physical queue."));
                return MakeUnexpected(Failure{});
            }

            return hint;
        }
    }

    for(usize heapUseIndex = 0u; heapUseIndex < m_heapUses.size(); ++heapUseIndex){
        HeapUse& heapUse = m_heapUses[heapUseIndex];
        if(heapUse.commandBuffer != &commandBuffer || heapUse.submissionToken.valid())
            continue;
        if(!submissionToken.matchesPhysicalQueue(heapUse.physicalQueue.index, heapUse.physicalQueue.deviceGeneration)){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: GpuDescriptorHeap command-buffer submission changed its exact physical queue."));
            return MakeUnexpected(Failure{});
        }

        commandBuffer.m_trackedDescriptorHeapUseID = heapUse.id;
        commandBuffer.m_trackedDescriptorHeapUseIndexHint = heapUseIndex;
        return heapUseIndex;
    }

    NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: GpuDescriptorHeap could not resolve command-buffer heap use for accepted submission {}."), submissionToken.value);
    return MakeUnexpected(Failure{});
}

void GpuDescriptorHeap::commitCommandBufferUseSubmissionLocked(TrackedCommandBuffer& commandBuffer, const QueueSubmissionToken& submissionToken, const usize heapUseIndex)noexcept{
    static_assert(IsTriviallyCopyable_V<QueueSubmissionToken>, "accepted descriptor-use publication must remain scalar-only");
    if(heapUseIndex >= m_heapUses.size())
        TerminateInvariant();

    HeapUse& heapUse = m_heapUses[heapUseIndex];
    if(heapUse.commandBuffer != &commandBuffer || heapUse.submissionToken.valid() || !submissionToken.matchesPhysicalQueue(heapUse.physicalQueue.index, heapUse.physicalQueue.deviceGeneration))
        TerminateInvariant();

    heapUse.submissionToken = submissionToken;
}

void GpuDescriptorHeap::discardCommandBufferUse(TrackedCommandBuffer& commandBuffer)noexcept{
    NothrowScopedLock lock(m_mutex);
    const usize hint = commandBuffer.m_trackedDescriptorHeapUseIndexHint;
    if(hint < m_heapUses.size()){
        HeapUse& hintUse = m_heapUses[hint];
        if(hintUse.id == commandBuffer.m_trackedDescriptorHeapUseID && hintUse.commandBuffer == &commandBuffer){
            hintUse.commandBuffer = nullptr;
            if(commandBuffer.m_referencedDescriptorHeaps.size() <= 1u){
                commandBuffer.m_trackedDescriptorHeapUseID = 0u;
                commandBuffer.m_trackedDescriptorHeapUseIndexHint = 0u;
                return;
            }
        }
    }
    for(HeapUse& heapUse : m_heapUses){
        if(heapUse.commandBuffer == &commandBuffer)
            heapUse.commandBuffer = nullptr;
    }
    commandBuffer.m_trackedDescriptorHeapUseID = 0u;
    commandBuffer.m_trackedDescriptorHeapUseIndexHint = 0u;
}

void GpuDescriptorHeap::releasePendingRecordingLease(const u64 descriptorBufferGeneration)noexcept{
    NothrowScopedLock lock(m_mutex);
    if(!m_initialized.load(MemoryOrder::relaxed) || descriptorBufferGeneration == 0u || descriptorBufferGeneration != m_descriptorBufferGeneration || m_activePendingRecordingLeaseCount == 0u)
        TerminateInvariant();

    if(m_activePendingRecordingLeaseCount == 1u){
        if(m_pendingRecordingCount > m_pendingRecording.size() || m_retiredCount > m_retired.size() || m_pendingRecordingCount > m_retired.size() - m_retiredCount)
            TerminateInvariant();

        for(usize pendingIndex = 0u; pendingIndex < m_pendingRecordingCount; ++pendingIndex){
            const GpuDescriptorHandle handle = m_pendingRecording[pendingIndex];
            if(!handle.valid() || handle.descriptorClass() >= GpuDescriptorClass::kCount)
                TerminateInvariant();

            SlotAllocator& allocator = allocatorForClass(handle.descriptorClass());
            const u32 slot = handle.slot();
            if(slot >= allocator.slotStates.size() || slot >= allocator.allocatedClasses.size() || allocator.slotStates[slot] != SlotState::PendingRecording || allocator.allocatedClasses[slot] != static_cast<u8>(handle.descriptorClass()))
                TerminateInvariant();
        }
    }

    --m_activePendingRecordingLeaseCount;
    if(m_activePendingRecordingLeaseCount != 0u)
        return;

    for(usize pendingIndex = 0u; pendingIndex < m_pendingRecordingCount; ++pendingIndex){
        const GpuDescriptorHandle handle = m_pendingRecording[pendingIndex];
        SlotAllocator& allocator = allocatorForClass(handle.descriptorClass());
        allocator.slotStates[handle.slot()] = SlotState::Retired;
        m_retired[m_retiredCount] = RetiredSlot{ m_lastHeapUseID, handle };
        ++m_retiredCount;
    }
    if(m_pendingRecordingCount != 0u)
        m_hasPendingRetirementWork.store(true, MemoryOrder::release);
    m_pendingRecordingCount = 0u;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

