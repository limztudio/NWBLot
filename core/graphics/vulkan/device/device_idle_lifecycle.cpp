// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include <core/graphics/vulkan/backend.h>
#include <core/graphics/vulkan/arena_names.h>
#include "device_detail.h"
#include <core/graphics/vulkan/descriptors/resource_bindings_detail.h>

#include <core/common/log.h>

#include <global/termination.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 Device::waitForIdle(){
    const VkResult res = waitForNativeIdle();
    if(res == VK_ERROR_DEVICE_LOST){
        markDeviceLost();
        captureDeviceLoss("wait idle");
        return false;
    }
    else if(res != VK_SUCCESS){
        NWB_LOGGER_CRITICAL_WARNING(FOUNDATION_TEXT("Vulkan: Failed to wait for device idle. {}"), ResultToString(res));
        return false;
    }

    for(const auto queue : m_physicalQueues){

        ScopedLock lock(queue->m_mutex);
        queue->collectCompletedCommandBuffers();
    }
    for(usize queueIndex = 0u; queueIndex < m_physicalQueues.size(); ++queueIndex)
        drainCompletionWatcherForQueue(static_cast<u16>(queueIndex), m_physicalQueues[queueIndex]->lastObservedFinishedID());
    m_scratchManager.collectCompletedChunks();
    m_accelStructInputManager.collectCompletedChunks();
    m_graphUploadStagingPool.collectCompletedChunks();
    m_gpuDescriptorHeap.collectRetired();

    return true;
}

void Device::runGarbageCollection(){
    if(isDeviceLost())
        return;

    for(const auto queue : m_physicalQueues){

        VkResult completionResult = VK_SUCCESS;
        {
            ScopedLock lock(queue->m_mutex);
            if(queue->m_lastFinishedID == queue->m_lastSubmittedID && queue->m_commandBuffersInFlight.empty())
                continue;
            completionResult = queue->updateLastFinishedID();
            if(completionResult == VK_SUCCESS)
                queue->collectCompletedCommandBuffers();
        }
        if(completionResult == VK_ERROR_DEVICE_LOST){
            captureDeviceLoss(VulkanArenaScope::s_QueueTimelineQueryContext);
            return;
        }
        if(completionResult != VK_SUCCESS){
            NWB_LOGGER_WARNING(FOUNDATION_TEXT("Vulkan: Failed to query queue timeline semaphore value: {}"), ResultToString(completionResult));
            return;
        }
    }
    m_scratchManager.collectCompletedChunks();
    m_accelStructInputManager.collectCompletedChunks();
    m_graphUploadStagingPool.collectCompletedChunks();
    m_gpuDescriptorHeap.collectRetired();
}

VkResult Device::waitForNativeIdle()noexcept{
    for(const auto queue : m_physicalQueues){

        queue->m_mutex.lock();
    }
    for(const auto nativeQueueState : m_nativeQueueStates){

        nativeQueueState->hostMutex.lock();
    }

    const VkResult result = isDeviceLost() ? VK_ERROR_DEVICE_LOST : m_context.deviceDispatch.vkDeviceWaitIdle(m_context.device);
    if(result == VK_SUCCESS){
        for(const auto queue : m_physicalQueues){
            queue->m_lastFinishedID = queue->m_lastSubmittedID;
            queue->m_lastObservedFinishedID.store(queue->m_lastFinishedID, MemoryOrder::release);
        }
    }

    for(usize nativeQueueIndex = m_nativeQueueStates.size(); nativeQueueIndex > 0u; --nativeQueueIndex)
        m_nativeQueueStates[nativeQueueIndex - 1u]->hostMutex.unlock();
    for(usize queueIndex = m_physicalQueues.size(); queueIndex > 0u; --queueIndex)
        m_physicalQueues[queueIndex - 1u]->m_mutex.unlock();
    return result;
}

void Device::prepareForDestructionAfterIdleOrLoss(){
    detachHostSignalBridgeAnchor();
    shutdownCompletionWatcher();

    usize activePendingRecordingLeaseCount = 0u;
    usize heapUseCount = 0u;
    {
        ScopedLock heapLock(m_gpuDescriptorHeap.m_mutex);
        activePendingRecordingLeaseCount = m_gpuDescriptorHeap.m_activePendingRecordingLeaseCount;
        heapUseCount = m_gpuDescriptorHeap.m_heapUses.size();
    }
    if(activePendingRecordingLeaseCount != 0u){
        NWB_LOGGER_WARNING(FOUNDATION_TEXT("Vulkan: Device teardown is discarding {} active GpuDescriptorHeap pending-recording leases."), activePendingRecordingLeaseCount);
    }
    if(heapUseCount != 0u){
        NWB_LOGGER_WARNING(FOUNDATION_TEXT("Vulkan: Device teardown is discarding {} command buffers that still reference GpuDescriptorHeap."), heapUseCount);
    }

    b8 descriptorLifecycleTransitioning = false;
    {
        ScopedLock descriptorLifecycleLock(m_descriptorBufferManager.m_lifecycleMutex);
        descriptorLifecycleTransitioning = m_descriptorBufferManager.m_lifecycleTransitioning;
    }
    if(descriptorLifecycleTransitioning){
        NWB_LOGGER_WARNING(FOUNDATION_TEXT("Vulkan: Device teardown is completing an interrupted descriptor-buffer lifecycle transition."));
    }

    {
        Alloc::ScratchArena scratchArena(VulkanArenaScope::s_PipelineCacheSaveArena);

        savePipelineCacheData(scratchArena);
    }
    m_gpuDescriptorHeap.shutdownForDeviceTeardown();
    m_descriptorBufferManager.shutdownForDeviceTeardown();
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


Expected<DeviceHandle> CreateDevice(const DeviceDesc& desc){
    if(!desc.nativeQueues || desc.nativeQueueCount == 0u || !desc.physicalQueues || desc.physicalQueueCount == 0u || !desc.getInstanceProcAddr || !desc.instanceDispatch.vkGetPhysicalDeviceProperties || !desc.deviceDispatch.vkDestroyDevice){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Device creation requires non-empty native and physical queue registries."));
        return MakeUnexpected(Failure{});
    }
    auto* device = NewArenaObject<Device>(desc.allocator.getObjectArena(), desc);
    if(!device || !device->m_queueRegistryReady){
        if(device)
            DestroyArenaObject(desc.allocator.getObjectArena(), device);
        return MakeUnexpected(Failure{});
    }
    return DeviceHandle(device, DeviceHandle::deleter_type(&desc.allocator.getObjectArena()), s_AdoptRef);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

