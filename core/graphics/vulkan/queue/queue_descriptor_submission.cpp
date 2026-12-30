// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "queue_descriptor_submission.h"
#include <core/graphics/vulkan/backend.h>

#include <core/common/log.h>


NWB_VULKAN_BEGIN


Queue::DescriptorSubmission::DescriptorSubmission(Queue& queue)noexcept
    : m_queue(queue)
    , m_descriptorBufferManager(queue.m_context.descriptorBufferManager)
{}


b8 Queue::DescriptorSubmission::prepareBatch(const Span<const Queue::BatchSubmitEntry> entries){
    b8 requiresDescriptorBufferLifecycle = false;
    b8 requiresDescriptorBufferValidation = false;
    GpuDescriptorHeap* submissionDescriptorHeap = nullptr;
    for(const Queue::BatchSubmitEntry& entry : entries){
        if(entry.numCmd == 0u)
            continue;
        for(usize i = 0u; i < entry.numCmd; ++i){
            auto& cmdList = *MakeNotNull(entry.ppCmd[i]);
            auto& tracked = *MakeNotNull(cmdList.m_currentCmdBuf.get());
            requiresDescriptorBufferLifecycle |= tracked.m_descriptorBufferManager != nullptr;
            requiresDescriptorBufferValidation |= (tracked.m_descriptorBufferManager != nullptr || cmdList.m_descriptorBuffersBound || tracked.m_descriptorBufferGeneration != 0u);
            for(const auto heap : tracked.m_referencedDescriptorHeaps){
                if(heap.get() != &m_queue.m_device.m_gpuDescriptorHeap){
                    NWB_LOGGER_CRITICAL_WARNING(FOUNDATION_TEXT("Vulkan: Command buffer references a foreign descriptor heap."));
                    return false;
                }
                submissionDescriptorHeap = heap.get();
            }
        }
    }
    return lockAndValidate(entries, requiresDescriptorBufferLifecycle, requiresDescriptorBufferValidation, submissionDescriptorHeap);
}

b8 Queue::DescriptorSubmission::lockAndValidate(Span<const Queue::BatchSubmitEntry> entries, const b8 requiresDescriptorBufferLifecycle, const b8 requiresDescriptorBufferValidation, GpuDescriptorHeap* const submissionDescriptorHeap){
    if(!submissionDescriptorHeap && !requiresDescriptorBufferLifecycle && !requiresDescriptorBufferValidation)
        return true;

    m_submissionDescriptorHeap = submissionDescriptorHeap;
    if(m_submissionDescriptorHeap){
        m_descriptorHeapLock = UniqueLock<Futex>(m_submissionDescriptorHeap->m_mutex);
        const GpuPhysicalQueueInfo* const queueInfo = m_queue.m_device.getPhysicalQueueInfo(m_queue.m_physicalQueue);
        if(!queueInfo || !m_submissionDescriptorHeap->m_initialized.load(MemoryOrder::relaxed) || !m_submissionDescriptorHeap->retainedResourcesReadyForQueueLocked(*queueInfo)){
            NWB_LOGGER_CRITICAL_WARNING(FOUNDATION_TEXT("Vulkan: Failed to submit command lists: descriptor heap contains a resource unavailable to this exact command queue"));
            return false;
        }
        if(++m_queue.m_submitDescriptorHeapUseStamp == 0u){
            m_queue.m_submitDescriptorHeapUseStamp = 1u;
            for(u32& stamp : m_queue.m_submitDescriptorHeapUseStamps)
                stamp = 0u;
        }
    }
    if(requiresDescriptorBufferLifecycle && m_descriptorBufferManager)
        m_descriptorBufferLifecycleLock = UniqueLock<Futex>(m_descriptorBufferManager->m_lifecycleMutex);

    if(requiresDescriptorBufferValidation){
        for(const Queue::BatchSubmitEntry& entry : entries){
            for(usize i = 0u; i < entry.numCmd; ++i){
                auto& cmdList = *MakeNotNull(entry.ppCmd[i]);
                auto& tracked = *MakeNotNull(cmdList.m_currentCmdBuf.get());
                if(
                    (cmdList.m_descriptorBuffersBound && !tracked.m_descriptorBufferManager)
                    || (!tracked.m_descriptorBufferManager && tracked.m_descriptorBufferGeneration != 0u)
                    || (tracked.m_descriptorBufferManager && tracked.m_descriptorBufferGeneration == 0u)
                    || (
                        tracked.m_descriptorBufferManager
                        && (
                            tracked.m_descriptorBufferManager != m_descriptorBufferManager
                            || m_descriptorBufferManager != &m_queue.m_device.m_descriptorBufferManager
                            || !m_descriptorBufferManager->m_enabled
                            || m_descriptorBufferManager->m_lifecycleTransitioning
                            || m_descriptorBufferManager->m_bindingGeneration == 0u
                            || tracked.m_descriptorBufferGeneration != m_descriptorBufferManager->m_bindingGeneration
                        )
                    )
                ){
                    NWB_LOGGER_CRITICAL_WARNING(FOUNDATION_TEXT("Vulkan: Failed to submit command lists: descriptor-buffer binding generation is stale"));
                    return false;
                }
            }
        }
    }
    return true;
}


b8 Queue::DescriptorSubmission::validateHeapUses(TrackedCommandBuffer& tracked, const QueueSubmissionToken& submissionToken){
    auto& descriptorHeapUseCommitTickets = m_queue.m_submitDescriptorHeapUseCommitTickets;
    auto& descriptorHeapUseStamps = m_queue.m_submitDescriptorHeapUseStamps;
    const u32 currentStamp = m_queue.m_submitDescriptorHeapUseStamp;
    for(const auto heap : tracked.m_referencedDescriptorHeaps){
        const auto heapUseIndex = heap->validateCommandBufferUseSubmissionLocked(tracked, submissionToken);
        if(!heapUseIndex)
            return false;
        if(heap.get() == m_submissionDescriptorHeap){
            if(*heapUseIndex >= descriptorHeapUseStamps.size())
                descriptorHeapUseStamps.resize(*heapUseIndex + 1u, 0u);
            if(descriptorHeapUseStamps[*heapUseIndex] == currentStamp){
                NWB_LOGGER_CRITICAL_WARNING(FOUNDATION_TEXT("Vulkan: Native submission contains a duplicate descriptor-heap use."));
                return false;
            }
            descriptorHeapUseStamps[*heapUseIndex] = currentStamp;
        }
        else{
            for(const DescriptorHeapUseCommitTicket& ticket : descriptorHeapUseCommitTickets){
                if(ticket.heap == heap && ticket.heapUseIndex == *heapUseIndex){
                    NWB_LOGGER_CRITICAL_WARNING(FOUNDATION_TEXT("Vulkan: Native submission contains a duplicate descriptor-heap use."));
                    return false;
                }
            }
        }
        descriptorHeapUseCommitTickets.push_back(DescriptorHeapUseCommitTicket{ .heap = heap, .commandBuffer = MakeNotNull(&tracked), .submissionToken = submissionToken, .heapUseIndex = *heapUseIndex, });
    }
    return true;
}


void Queue::DescriptorSubmission::releaseLocks()noexcept{
    if(m_descriptorBufferLifecycleLock.owns_lock()){
        auto& lifecycleMutex = *MakeNotNull(m_descriptorBufferLifecycleLock.release());
        lifecycleMutex.unlock();
    }
    if(m_descriptorHeapLock.owns_lock()){
        auto& heapMutex = *MakeNotNull(m_descriptorHeapLock.release());
        heapMutex.unlock();
    }
}

void Queue::DescriptorSubmission::commitAndRelease()noexcept{
    for(const DescriptorHeapUseCommitTicket& ticket : m_queue.m_submitDescriptorHeapUseCommitTickets)
        ticket.heap->commitCommandBufferUseSubmissionLocked(*ticket.commandBuffer, ticket.submissionToken, ticket.heapUseIndex);
    releaseLocks();
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

