// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "backend_context.h"

#include <core/graphics/vulkan/presentation/swap_chain_surface_policy.h>
#include <core/graphics/vulkan/arena_names.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


BeginFrameResult BackendContext::beginFrame(){
    UniqueLock<Futex> lifecycleLock(m_swapChainLifecycle.m_swapChainLifecycleMutex);
    BeginFrameResult result;
    const auto captureDeviceLossAfterUnlock = [&](const AStringView context){
        DeviceHandle device = m_rhiDevice;
        if(!device || !device->isDeviceLost())
            return;
        m_swapChainLifecycle.m_swapChainLifecycleState = SwapChainLifecycleState::NeedsDestroy;
        lifecycleLock.unlock();
        device->captureDeviceLoss(context);
    };

    if(m_swapChainLifecycle.m_swapChainLifecycleState != SwapChainLifecycleState::Ready || m_frameAcquired){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Cannot begin a Vulkan frame while the previous acquired swap-chain image remains unresolved"));
        return result;
    }

    if(!cancelFramePresentationSignalDeferred(nullptr, lifecycleLock)){
        m_swapChainLifecycle.m_swapChainLifecycleState = SwapChainLifecycleState::NeedsDestroy;
        if(m_rhiDevice && m_rhiDevice->isDeviceLost())
            captureDeviceLossAfterUnlock(VulkanArenaScope::s_PresentationSignalCancellationContext);
        return result;
    }
    m_swapChainIndex = Limit<u32>::s_Max;
    m_frameAbandonmentComplete = false;

    if(!m_rhiDevice || !m_swapChain || m_acquireSyncSlots.empty()){
        NWB_LOGGER_WARNING(FOUNDATION_TEXT("Vulkan: beginFrame skipped because swap chain or acquire synchronization is not ready."));
        return result;
    }

    if(m_acquireSyncSlotIndex >= m_acquireSyncSlots.size())
        m_acquireSyncSlotIndex = 0u;
    AcquireSyncSlot& slot = m_acquireSyncSlots[m_acquireSyncSlotIndex];
    if(!prepareAcquireSyncSlot(slot)){
        m_rhiDevice->quarantineDevice();
        m_swapChainLifecycle.m_swapChainLifecycleState = SwapChainLifecycleState::NeedsDestroy;
        if(m_rhiDevice->isDeviceLost()){
            captureDeviceLossAfterUnlock(VulkanArenaScope::s_AcquireSlotReuseContext);
            return result;
        }
        NWB_LOGGER_CRITICAL_WARNING(FOUNDATION_TEXT("Vulkan: Failed to prepare the next acquire synchronization slot."));
        return result;
    }

    u32 acquiredIndex = Limit<u32>::s_Max;
    const VkResult acquireResult = m_deviceDispatch.vkAcquireNextImageKHR(m_vulkanDevice, m_swapChain, UINT64_MAX, slot.semaphore, slot.fence, &acquiredIndex);
    if(acquireResult == VK_ERROR_OUT_OF_DATE_KHR){
        VkSurfaceCapabilitiesKHR surfaceCaps = {};
        const VkResult capabilitiesResult = m_instanceDispatch.vkGetPhysicalDeviceSurfaceCapabilitiesKHR(m_vulkanPhysicalDevice, m_windowSurface, &surfaceCaps);
        if(capabilitiesResult != VK_SUCCESS){
            NWB_LOGGER_WARNING(FOUNDATION_TEXT("Vulkan: Failed to query surface capabilities for a requested resize. {}"), ResultToString(capabilitiesResult));
            return result;
        }
        const VkExtent2D extent = SwapChainSurfacePolicy::ResolveExtent(surfaceCaps, m_swapChainState.backBufferWidth, m_swapChainState.backBufferHeight);
        result.suggestedWidth = extent.width;
        result.suggestedHeight = extent.height;
        result.status = BeginFrameStatus::ResizeRequired;
        return result;
    }
    if(acquireResult != VK_SUCCESS && acquireResult != VK_SUBOPTIMAL_KHR){
        if(acquireResult == VK_ERROR_DEVICE_LOST){
            m_rhiDevice->markDeviceLost();
            captureDeviceLossAfterUnlock(VulkanArenaScope::s_AcquireNextImageContext);
            return result;
        }
        NWB_LOGGER_WARNING(FOUNDATION_TEXT("Vulkan: Failed to acquire next swap chain image. {}"), ResultToString(acquireResult));
        return result;
    }

    slot.state = AcquireSyncSlotState::AcquirePending;
    const u32 acquiredSlotIndex = m_acquireSyncSlotIndex;
    m_acquireSyncSlotIndex = (m_acquireSyncSlotIndex + 1u) % static_cast<u32>(m_acquireSyncSlots.size());
    m_frameAcquired = true;
    const auto consumerToken = m_rhiDevice->deferAcquiredImageSemaphore(slot.semaphore);
    if(!consumerToken || !consumerToken->valid()){
        slot.consumerToken = {};
        slot.state = AcquireSyncSlotState::Unconsumed;
        m_rhiDevice->quarantineDevice();
        m_swapChainLifecycle.m_swapChainLifecycleState = SwapChainLifecycleState::NeedsDestroy;
        if(m_rhiDevice->isDeviceLost()){
            captureDeviceLossAfterUnlock(VulkanArenaScope::s_AcquiredImageSemaphoreBridgeContext);
            return result;
        }
        NWB_LOGGER_CRITICAL_WARNING(FOUNDATION_TEXT("Vulkan: Failed to bridge an acquired WSI semaphore into a queue completion token."));
        return result;
    }
    const auto resolvedToken = m_rhiDevice->tryResolveDeferredAcquireSemaphore(slot.semaphore);
    if(resolvedToken.has_value()){
        slot.consumerToken = *resolvedToken;
        slot.state = AcquireSyncSlotState::ConsumerAccepted;
    }
    else{
        slot.consumerToken = {};
        slot.state = AcquireSyncSlotState::DeferredWait;
    }
    m_activeAcquireSyncSlotIndex = acquiredSlotIndex;

    if(acquiredIndex >= m_swapChainImages.size() || !m_swapChainImages[acquiredIndex].rhiHandle){
        NWB_LOGGER_CRITICAL_WARNING(FOUNDATION_TEXT("Vulkan: Acquired swap-chain image index does not identify a live back buffer."));
        m_rhiDevice->quarantineDevice();
        m_swapChainLifecycle.m_swapChainLifecycleState = SwapChainLifecycleState::NeedsDestroy;
        return result;
    }

    const SwapChainImage& swapChainImage = m_swapChainImages[acquiredIndex];
    result.backBuffer.texture = swapChainImage.rhiHandle;
    result.backBuffer.availabilityCompletion = *consumerToken;
    result.backBuffer.nativeInitialState = swapChainImage.presentationState.nativeInitialState();
    result.backBuffer.index = acquiredIndex;
    result.status = BeginFrameStatus::Acquired;
    FOUNDATION_ASSERT(result.acquired());

    m_swapChainIndex = acquiredIndex;
    m_frameAbandonmentComplete = false;
    return result;
}

b8 BackendContext::abandonAcquiredFrame(){
    UniqueLock<Futex> lifecycleLock(m_swapChainLifecycle.m_swapChainLifecycleMutex);
    if(m_swapChainLifecycle.m_swapChainLifecycleState != SwapChainLifecycleState::Ready)
        return false;
    UniqueLock<Futex> presentationLock(m_framePresentation.m_framePresentationMutex);
    m_framePresentation.m_framePresentationCondition.wait(presentationLock, [this]()noexcept{ return m_framePresentation.m_framePresentationSignalState != FramePresentationSignalState::Queued; });
    if(!m_frameAcquired)
        return true;
    if(m_frameAbandonmentComplete){
        FOUNDATION_ASSERT(m_swapChainIndex == Limit<u32>::s_Max);
        FOUNDATION_ASSERT(m_framePresentation.m_framePresentationSignalState == FramePresentationSignalState::Idle);
        return true;
    }
    if(!m_rhiDevice){
        NWB_LOGGER_CRITICAL_WARNING(FOUNDATION_TEXT("Vulkan: Cannot abandon an acquired frame without a live RHI device."));
        FOUNDATION_ASSERT_MSG(false, FOUNDATION_TEXT("A valid acquired frame must retain its RHI device"));
        m_swapChainIndex = Limit<u32>::s_Max;
        return false;
    }
    if(m_rhiDevice->requiresRecreation()){
        m_swapChainIndex = Limit<u32>::s_Max;
        m_swapChainLifecycle.m_swapChainLifecycleState = SwapChainLifecycleState::NeedsDestroy;
        return false;
    }

    const b8 currentImageReady = m_swapChain && m_swapChainIndex < m_swapChainImages.size() && m_swapChainIndex < m_presentSemaphores.size() && m_swapChainImages[m_swapChainIndex].rhiHandle && m_presentSemaphores[m_swapChainIndex] != VK_NULL_HANDLE;
    const b8 presentationSignalIdle =
        m_framePresentation.m_framePresentationSignalState == FramePresentationSignalState::Idle
        && m_framePresentation.m_framePresentationSemaphore == VK_NULL_HANDLE
        && !m_framePresentation.m_framePresentationQueue.valid()
        && m_framePresentation.m_framePresentationSwapChainIndex == Limit<u32>::s_Max
    ;
    const b8 presentationSignalTracked =
        currentImageReady
        && m_framePresentation.m_framePresentationSignalState != FramePresentationSignalState::Idle
        && m_framePresentation.m_framePresentationSemaphore == m_presentSemaphores[m_swapChainIndex]
        && m_framePresentation.m_framePresentationSwapChainIndex == m_swapChainIndex
    ;
    const b8 abandonmentReady = currentImageReady && (presentationSignalIdle || presentationSignalTracked);
    m_swapChainIndex = Limit<u32>::s_Max;
    if(!abandonmentReady){
        NWB_LOGGER_CRITICAL_WARNING(FOUNDATION_TEXT("Vulkan: Acquired-frame abandonment preconditions failed; forcing device teardown."));
        m_rhiDevice->quarantineDevice();
        return false;
    }

    presentationLock.unlock();
    if(m_activeAcquireSyncSlotIndex < m_acquireSyncSlots.size()){
        AcquireSyncSlot& activeSlot = m_acquireSyncSlots[m_activeAcquireSyncSlotIndex];
        if(activeSlot.state == AcquireSyncSlotState::DeferredWait){
            const auto flushed = m_rhiDevice->flushDeferredAcquireSemaphore(activeSlot.semaphore);
            if(flushed && flushed->valid()){
                activeSlot.consumerToken = *flushed;
                activeSlot.state = AcquireSyncSlotState::ConsumerAccepted;
            }
            else{
                m_rhiDevice->quarantineDevice();
            }
        }
        m_activeAcquireSyncSlotIndex = Limit<u32>::s_Max;
    }
    if(!cancelFramePresentationSignalDeferred(nullptr, lifecycleLock)){
        DeviceHandle device = m_rhiDevice;
        if(lifecycleLock.owns_lock()){
            if(m_swapChainLifecycle.m_swapChainLifecycleState == SwapChainLifecycleState::Ready)
                m_swapChainLifecycle.m_swapChainLifecycleState = SwapChainLifecycleState::NeedsDestroy;
            lifecycleLock.unlock();
        }
        if(device)
            device->quarantineDevice();
        if(device && device->isDeviceLost())
            device->captureDeviceLoss(VulkanArenaScope::s_AbandonedPresentationSignalIdleContext);
        NWB_LOGGER_CRITICAL_WARNING(FOUNDATION_TEXT("Vulkan: Failed to retire the abandoned presentation signal; forcing device teardown."));
        return false;
    }

    m_frameAbandonmentComplete = true;
    return true;
}

Expected<b8, PresentationFailure> BackendContext::present(){
    b8 presentationAccepted = false;
    UniqueLock<Futex> lifecycleLock(m_swapChainLifecycle.m_swapChainLifecycleMutex);
    VkResult res = VK_SUCCESS;
    const auto captureDeviceLossAfterUnlock = [&](const AStringView context, UniqueLock<Futex>* const presentationLock = nullptr){
        DeviceHandle device = m_rhiDevice;
        if(!device || !device->isDeviceLost())
            return;
        m_swapChainLifecycle.m_swapChainLifecycleState = SwapChainLifecycleState::NeedsDestroy;
        if(presentationLock && presentationLock->owns_lock())
            presentationLock->unlock();
        if(lifecycleLock.owns_lock())
            lifecycleLock.unlock();
        device->captureDeviceLoss(context);
    };

    if(m_swapChainLifecycle.m_swapChainLifecycleState != SwapChainLifecycleState::Ready)
        return MakeUnexpected(PresentationFailure{ presentationAccepted });

    if(!m_rhiDevice || !m_frameAcquired || !m_swapChain || m_presentSemaphores.empty() || m_swapChainImages.empty()){
        NWB_LOGGER_WARNING(FOUNDATION_TEXT("Vulkan: present skipped because its device, acquired frame, or swap-chain resources are not ready."));
        if(!cancelFramePresentationSignalDeferred(nullptr, lifecycleLock)){
            captureDeviceLossAfterUnlock(VulkanArenaScope::s_PresentationSignalCancellationContext);
            NWB_LOGGER_CRITICAL_WARNING(FOUNDATION_TEXT("Vulkan: Failed to cancel presentation synchronization after an invalid present."));
        }
        return MakeUnexpected(PresentationFailure{ presentationAccepted });
    }

    if(m_swapChainIndex >= m_presentSemaphores.size() || m_swapChainIndex >= m_swapChainImages.size()){
        if(!cancelFramePresentationSignalDeferred(nullptr, lifecycleLock)){
            captureDeviceLossAfterUnlock(VulkanArenaScope::s_PresentationSignalCancellationContext);
            NWB_LOGGER_CRITICAL_WARNING(FOUNDATION_TEXT("Vulkan: Failed to cancel presentation synchronization for an invalid image index."));
        }
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Cannot present Vulkan swap-chain image because its acquired index is invalid"));
        return MakeUnexpected(PresentationFailure{ presentationAccepted });
    }

    const VkSemaphore& semaphore = m_presentSemaphores[m_swapChainIndex];

    b8 frameSignalAccepted = false;
    {
        ScopedLock presentationLock(m_framePresentation.m_framePresentationMutex);
        frameSignalAccepted = m_framePresentation.m_framePresentationSignalState == FramePresentationSignalState::Accepted && m_framePresentation.m_framePresentationSwapChainIndex == m_swapChainIndex && m_framePresentation.m_framePresentationSemaphore == semaphore;
    }

    if(!frameSignalAccepted){
        if(!cancelFramePresentationSignalDeferred(nullptr, lifecycleLock)){
            captureDeviceLossAfterUnlock(VulkanArenaScope::s_PresentationSignalCancellationContext);
            NWB_LOGGER_CRITICAL_WARNING(FOUNDATION_TEXT("Vulkan: Failed to cancel the previous presentation-signal claim."));
            return MakeUnexpected(PresentationFailure{ presentationAccepted });
        }

        SwapChainImage& swapChainImage = m_swapChainImages[m_swapChainIndex];
        const VulkanDetail::DirectPresentTransitionPolicy::Enum transitionPolicy = VulkanDetail::ResolveDirectPresentTransitionPolicy(swapChainImage.presentationState.nativeInitialState());
        const GpuPhysicalQueueId primaryGraphicsQueue = m_rhiDevice->getPrimaryPhysicalQueue(CommandQueue::Graphics);
        if(!swapChainImage.rhiHandle || transitionPolicy == VulkanDetail::DirectPresentTransitionPolicy::Invalid || !primaryGraphicsQueue.valid()){
            if(!cancelFramePresentationSignalDeferred(nullptr, lifecycleLock)){
                captureDeviceLossAfterUnlock(VulkanArenaScope::s_PresentationSignalCancellationContext);
                NWB_LOGGER_CRITICAL_WARNING(FOUNDATION_TEXT("Vulkan: Failed to cancel presentation synchronization after invalid direct presentation state."));
            }
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Direct presentation transition preconditions failed."));
            return MakeUnexpected(PresentationFailure{ presentationAccepted });
        }

        if(!m_directPresentCommandList || m_directPresentQueue != primaryGraphicsQueue){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Direct presentation command list was not prepared for the current Graphics queue."));
            return MakeUnexpected(PresentationFailure{ presentationAccepted });
        }
        if(!recordDirectPresentTransition(transitionPolicy, swapChainImage.rhiHandle.get()))
            return MakeUnexpected(PresentationFailure{ presentationAccepted });
        auto& directCommandList = *MakeNotNull(m_directPresentCommandList.get());

        const QueueSubmissionPreSubmitHook presentationSignalHook = claimFramePresentationSignal();
        if(!presentationSignalHook.valid()){
            if(!cancelFramePresentationSignalDeferred(nullptr, lifecycleLock)){
                captureDeviceLossAfterUnlock(VulkanArenaScope::s_PresentationSignalCancellationContext);
                NWB_LOGGER_CRITICAL_WARNING(FOUNDATION_TEXT("Vulkan: Failed to cancel presentation synchronization after claim rejection."));
            }
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to claim direct presentation on the primary Graphics queue."));
            return MakeUnexpected(PresentationFailure{ presentationAccepted });
        }

        QueueSubmissionDesc submitDesc;
        submitDesc.setPreSubmitHook(presentationSignalHook);
        const Array<CommandList*, 1> directCommandLists = {{ &directCommandList }};
        const auto directSubmission = m_rhiDevice->executeCommandListsInternal(directCommandLists.data(), directCommandLists.size(), primaryGraphicsQueue, submitDesc, false, Device::DeviceLossDiagnosticPolicy::Defer);
        if(!directSubmission){
            if(!cancelFramePresentationSignalDeferred(&presentationSignalHook, lifecycleLock))
                NWB_LOGGER_CRITICAL_WARNING(FOUNDATION_TEXT("Vulkan: Failed to cancel presentation synchronization after submit rejection."));
            captureDeviceLossAfterUnlock(VulkanArenaScope::s_QueueSubmitContext);
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Direct presentation transition/signal submission was rejected."));
            return MakeUnexpected(PresentationFailure{ presentationAccepted });
        }
        if(!confirmFramePresentationSignal(presentationSignalHook, directSubmission->token)){
            if(!cancelFramePresentationSignalDeferred(&presentationSignalHook, lifecycleLock))
                NWB_LOGGER_CRITICAL_WARNING(FOUNDATION_TEXT("Vulkan: Failed to cancel presentation synchronization after confirmation rejection."));
            captureDeviceLossAfterUnlock(VulkanArenaScope::s_PresentationSignalCancellationContext);
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Accepted direct presentation submission failed signal confirmation/tracking."));
            return MakeUnexpected(PresentationFailure{ presentationAccepted });
        }

        frameSignalAccepted = true;
    }

    UniqueLock<Futex> presentationLock(m_framePresentation.m_framePresentationMutex);
    frameSignalAccepted = m_framePresentation.m_framePresentationSignalState == FramePresentationSignalState::Accepted && m_framePresentation.m_framePresentationSwapChainIndex == m_swapChainIndex && m_framePresentation.m_framePresentationSemaphore == semaphore;
    if(!frameSignalAccepted){
        NWB_LOGGER_CRITICAL_WARNING(FOUNDATION_TEXT("Vulkan: Presentation signal state changed before native present."));
        return MakeUnexpected(PresentationFailure{ presentationAccepted });
    }
    const QueueSubmissionToken presentationSubmission = m_framePresentation.m_framePresentationSubmission;

    VkPresentInfoKHR presentInfo = {};
    presentInfo.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
    presentInfo.waitSemaphoreCount = 1;
    presentInfo.pWaitSemaphores = &semaphore;
    presentInfo.swapchainCount = 1;
    presentInfo.pSwapchains = &m_swapChain;
    presentInfo.pImageIndices = &m_swapChainIndex;

    if(!m_rhiDevice){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Presentation requires a synchronized RHI device owner."));
        return MakeUnexpected(PresentationFailure{ presentationAccepted });
    }
    const auto nativePresent = m_rhiDevice->presentNativeQueue(m_presentNativeQueueIndex, presentInfo);
    if(!nativePresent){
        presentationLock.unlock();
        if(!cancelFramePresentationSignalDeferred(nullptr, lifecycleLock))
            NWB_LOGGER_CRITICAL_WARNING(FOUNDATION_TEXT("Vulkan: Failed to retire a presentation signal after native present rejection."));
        captureDeviceLossAfterUnlock(VulkanArenaScope::s_NativePresentAdmissionContext, &presentationLock);
        return MakeUnexpected(PresentationFailure{ presentationAccepted });
    }
    res = *nativePresent;
    presentationAccepted = VulkanDetail::IsQueuePresentationAccepted(res);
    const VulkanDetail::QueuePresentWaitDisposition::Enum presentWaitDisposition = VulkanDetail::ClassifyQueuePresentWaitDisposition(res);
    m_swapChainImages[m_swapChainIndex].presentationState.observeQueuePresentWaitDisposition(presentWaitDisposition);
    if(presentWaitDisposition != VulkanDetail::QueuePresentWaitDisposition::Consumed){
        if(presentWaitDisposition == VulkanDetail::QueuePresentWaitDisposition::DeviceLost){
            m_rhiDevice->markDeviceLost();
            captureDeviceLossAfterUnlock(VulkanArenaScope::s_PresentContext, &presentationLock);
            return MakeUnexpected(PresentationFailure{ presentationAccepted });
        }
        presentationLock.unlock();
        if(!cancelFramePresentationSignalDeferred(nullptr, lifecycleLock)){
            NWB_LOGGER_CRITICAL_WARNING(FOUNDATION_TEXT("Vulkan: Failed to retire the unconsumed presentation signal; forcing device teardown."));
            captureDeviceLossAfterUnlock(VulkanArenaScope::s_UnconsumedPresentationSignalIdleContext, &presentationLock);
            return MakeUnexpected(PresentationFailure{ presentationAccepted });
        }
        NWB_LOGGER_WARNING(FOUNDATION_TEXT("Vulkan: Queue present failed. {}"), ResultToString(res));
        return MakeUnexpected(PresentationFailure{ presentationAccepted });
    }

    if(m_activeAcquireSyncSlotIndex < m_acquireSyncSlots.size()){
        AcquireSyncSlot& activeSlot = m_acquireSyncSlots[m_activeAcquireSyncSlotIndex];
        if(activeSlot.state == AcquireSyncSlotState::DeferredWait){
            const auto resolved = m_rhiDevice->tryResolveDeferredAcquireSemaphore(activeSlot.semaphore);
            if(resolved.has_value()){
                activeSlot.consumerToken = *resolved;
                activeSlot.state = AcquireSyncSlotState::ConsumerAccepted;
            }
            else{
                const auto flushed = m_rhiDevice->flushDeferredAcquireSemaphore(activeSlot.semaphore);
                if(flushed && flushed->valid()){
                    activeSlot.consumerToken = *flushed;
                    activeSlot.state = AcquireSyncSlotState::ConsumerAccepted;
                }
                else{
                    m_rhiDevice->quarantineDevice();
                }
            }
        }
        m_activeAcquireSyncSlotIndex = Limit<u32>::s_Max;
    }
    resetFramePresentationSignal();
    m_frameAcquired = false;
    m_frameAbandonmentComplete = false;
    m_swapChainIndex = Limit<u32>::s_Max;
    presentationLock.unlock();
    if(!(res == VK_SUCCESS || res == VK_ERROR_OUT_OF_DATE_KHR || res == VK_SUBOPTIMAL_KHR)){
        NWB_LOGGER_WARNING(FOUNDATION_TEXT("Vulkan: Queue present consumed synchronization but requires recreation. {}"), ResultToString(res));
        return MakeUnexpected(PresentationFailure{ presentationAccepted });
    }

    while(m_framesInFlight.size() >= m_maxFramesInFlight){
        const QueueSubmissionToken frameToken = m_framesInFlight.front();
        if(!m_rhiDevice->waitForSubmissionTokenInternal(frameToken, Device::DeviceLossDiagnosticPolicy::Defer)){
            if(!m_rhiDevice->isDeviceLost())
                m_rhiDevice->quarantineDevice();
            captureDeviceLossAfterUnlock("frame synchronization token wait", &presentationLock);
            return MakeUnexpected(PresentationFailure{ presentationAccepted });
        }
        m_framesInFlight.popFront();
    }

    if(!presentationSubmission.valid()){
        NWB_LOGGER_CRITICAL_WARNING(FOUNDATION_TEXT("Vulkan: Failed to acquire a frame synchronization token; forcing device teardown."));
        m_rhiDevice->quarantineDevice();
        return MakeUnexpected(PresentationFailure{ presentationAccepted });
    }
    m_framesInFlight.pushBack(presentationSubmission);

    return presentationAccepted;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 BackendContext::ensureDirectPresentCommandList(const GpuPhysicalQueueId& executionQueue){
    if(!m_rhiDevice || !executionQueue.valid())
        return false;
    if(m_directPresentCommandList && m_directPresentQueue == executionQueue)
        return true;
    resetDirectPresentCommandList();
    CommandListParameters commandListParams;
    commandListParams.setPhysicalQueue(executionQueue);
    auto commandList = m_rhiDevice->createCommandList(commandListParams);
    if(!commandList)
        return false;
    m_directPresentCommandList = Move(*commandList);
    m_directPresentQueue = executionQueue;
    return true;
}

void BackendContext::resetDirectPresentCommandList()noexcept{
    m_directPresentCommandList.reset();
    m_directPresentQueue = {};
}

b8 BackendContext::recordDirectPresentTransition(const VulkanDetail::DirectPresentTransitionPolicy::Enum transitionPolicy, Texture* backbufferTexture){
    CommandList* const directCommandList = m_directPresentCommandList.get();
    if(!directCommandList || !backbufferTexture)
        return false;
    directCommandList->open();
    if(!directCommandList->hasCommandBuffer() || !directCommandList->isRecording() || directCommandList->commandRecordingFailed()){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to open the direct presentation command list."));
        return false;
    }
    if(transitionPolicy == VulkanDetail::DirectPresentTransitionPolicy::PreservePresent){
        directCommandList->beginTrackingTextureState(backbufferTexture, s_AllSubresources, ResourceStates::Present);
    }
    directCommandList->setTextureState(backbufferTexture, s_AllSubresources, ResourceStates::Present);
    directCommandList->commitBarriers();
    if(!directCommandList->hasCommandBuffer() || !directCommandList->isRecording() || directCommandList->commandRecordingFailed()){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to record the direct presentation transition."));
        return false;
    }
    directCommandList->close();
    if(!directCommandList->hasCommandBuffer() || directCommandList->isRecording() || directCommandList->commandRecordingFailed()){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to close the direct presentation command list."));
        return false;
    }
    return true;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

