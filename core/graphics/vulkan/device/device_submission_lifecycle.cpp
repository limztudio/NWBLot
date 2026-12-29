// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include <core/graphics/vulkan/backend.h>

#include <core/common/log.h>

#include <global/atomic.h>
#include <global/termination.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


const Device::SubmissionOperationLease*& Device::SubmissionOperationLease::ActiveLease()noexcept{
    static thread_local const SubmissionOperationLease* s_ActiveLease = nullptr;
    return s_ActiveLease;
}

b8 Device::SubmissionOperationLease::ActiveFor(const Device& device)noexcept{
    for(const SubmissionOperationLease* lease = ActiveLease(); lease; lease = lease->m_previousActiveLease){
        if(lease->m_device == &device)
            return true;
    }
    return false;
}

Device::SubmissionOperationLease::SubmissionOperationLease(Device& device)noexcept{
    if(!device.beginSubmissionOperation())
        return;
    m_device = &device;
    m_previousActiveLease = ActiveLease();
    ActiveLease() = this;
}

Device::SubmissionOperationLease::~SubmissionOperationLease()noexcept{
    if(!m_device)
        return;
    FOUNDATION_FATAL_ASSERT(ActiveLease() == this);
    ActiveLease() = m_previousActiveLease;
    m_device->endSubmissionOperation();
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 Device::beginSubmissionOperation()noexcept{
    u64 state = m_submissionOperationState.load(MemoryOrder::acquire);
    for(;;){
        if((state & s_SubmissionDrainBit) != 0u || requiresRecreation() || (state & s_SubmissionOperationCountMask) == s_SubmissionOperationCountMask)
            return false;
        if(m_submissionOperationState.compare_exchange_weak(state, state + 1u, MemoryOrder::acquire, MemoryOrder::relaxed))
            return true;
    }
}

void Device::endSubmissionOperation()noexcept{
    const u64 prev = m_submissionOperationState.fetch_sub(1u, MemoryOrder::acq_rel);
    if((prev & s_SubmissionOperationCountMask) == 0u)
        TerminateInvariant();
    if(prev == (s_SubmissionDrainBit | 1u))
        m_submissionOperationState.notify_all();
}

b8 Device::beginLifecycleDrain()noexcept{
    if(submissionOperationActiveOnCurrentThread())
        return false;

    u64 state = m_submissionOperationState.load(MemoryOrder::acquire);
    for(;;){
        if((state & s_SubmissionDrainBit) != 0u)
            return false;
        if(m_submissionOperationState.compare_exchange_weak(state, state | s_SubmissionDrainBit, MemoryOrder::acq_rel, MemoryOrder::acquire))
            break;
    }

    state |= s_SubmissionDrainBit;
    while((state & s_SubmissionOperationCountMask) != 0u){
        m_submissionOperationState.wait(state, MemoryOrder::acquire);
        state = m_submissionOperationState.load(MemoryOrder::acquire);
        FOUNDATION_FATAL_ASSERT((state & s_SubmissionDrainBit) != 0u);
    }
    return true;
}

void Device::endLifecycleDrain()noexcept{
    const b8 lifecycleDestructionPrepared = m_lifecycleDestructionPrepared.load(MemoryOrder::acquire);
    const u64 submissionOperationState = m_submissionOperationState.load(MemoryOrder::acquire);
    FOUNDATION_FATAL_ASSERT(!lifecycleDestructionPrepared);
    FOUNDATION_FATAL_ASSERT(submissionOperationState == s_SubmissionDrainBit);
    m_submissionOperationState.store(0u, MemoryOrder::release);
}

b8 Device::sealLifecycleDrainForDestruction()noexcept{
    if(m_submissionOperationState.load(MemoryOrder::acquire) != s_SubmissionDrainBit)
        return false;
    m_lifecycleDestructionPrepared.store(true, MemoryOrder::release);
    return true;
}

Expected<QueueSubmissionToken> Device::deferAcquiredImageSemaphore(const VkSemaphore semaphore){
    SubmissionOperationLease submissionOperation(*this);
    if(!submissionOperation.valid() || semaphore == VK_NULL_HANDLE)
        return MakeUnexpected(Failure{});

    const GpuPhysicalQueueId executionQueue = getPrimaryPhysicalQueue(CommandQueue::Graphics);
    Queue* const queue = getQueue(executionQueue);
    if(!queue)
        return MakeUnexpected(Failure{});

    return queue->stageAcquiredImageSemaphore(semaphore);
}

Optional<QueueSubmissionToken> Device::tryResolveDeferredAcquireSemaphore(const VkSemaphore semaphore)noexcept{
    if(semaphore == VK_NULL_HANDLE)
        return {};

    const GpuPhysicalQueueId executionQueue = getPrimaryPhysicalQueue(CommandQueue::Graphics);
    Queue* const queue = getQueue(executionQueue);
    if(!queue)
        return {};

    return queue->tryResolveDeferredAcquireSemaphore(semaphore);
}

Expected<QueueSubmissionToken> Device::flushDeferredAcquireSemaphore(const VkSemaphore semaphore){
    SubmissionOperationLease submissionOperation(*this);
    if(!submissionOperation.valid() || semaphore == VK_NULL_HANDLE)
        return MakeUnexpected(Failure{});

    const GpuPhysicalQueueId executionQueue = getPrimaryPhysicalQueue(CommandQueue::Graphics);
    Queue* const queue = getQueue(executionQueue);
    if(!queue)
        return MakeUnexpected(Failure{});

    return queue->flushDeferredAcquireSemaphore(semaphore);
}

Expected<VkResult> Device::presentNativeQueue(const u32 nativeQueueIndex, const VkPresentInfoKHR& presentInfo){
    SubmissionOperationLease submissionOperation(*this);
    if(!submissionOperation.valid())
        return MakeUnexpected(Failure{});
    if(nativeQueueIndex >= m_nativeQueueStates.size()){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Presentation references an invalid canonical native queue state."));
        return MakeUnexpected(Failure{});
    }

    FOUNDATION_ASSERT(m_nativeQueueStates[nativeQueueIndex]->queue != VK_NULL_HANDLE);
    NativeQueueState& nativeQueue = *m_nativeQueueStates[nativeQueueIndex];
    ScopedLock hostLock(nativeQueue.hostMutex);
    if(submissionsBlocked())
        return MakeUnexpected(Failure{});
    return m_context.deviceDispatch.vkQueuePresentKHR(nativeQueue.queue, &presentInfo);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

