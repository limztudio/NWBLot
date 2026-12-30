// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include <core/graphics/vulkan/backend.h>
#include <core/graphics/vulkan/arena_names.h>

#include <core/common/log.h>

#include <global/scope_exit.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


Expected<GpuHostSignalToken> Device::allocateHostSignal(){
    if(isDeviceLost() || m_lifecycleDestructionPrepared.load(MemoryOrder::acquire))
        return MakeUnexpected(Failure{});

    ScopedLock lock(m_hostSignalMutex);
    for(usize slotIndex = 0u; slotIndex < m_hostSignalSlots.size(); ++slotIndex){
        HostSignalSlot& slot = m_hostSignalSlots[slotIndex];
        if(slot.inUse || slot.semaphore == VK_NULL_HANDLE)
            continue;
        if(slot.signaledValue == Limit<u64>::s_Max)
            continue;
        slot.targetValue = slot.signaledValue + 1u;
        slot.inUse = true;
        slot.waitedByGpu = false;
        slot.canceled = false;
        return GpuHostSignalToken{ slot.targetValue, static_cast<u32>(slotIndex), m_deviceGeneration };
    }

    if(m_hostSignalSlots.size() >= static_cast<usize>(Limit<u32>::s_Max))
        return MakeUnexpected(Failure{});

    auto timelineInfo = VulkanDetail::MakeVkStruct<VkSemaphoreTypeCreateInfo>(VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO);
    timelineInfo.semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE;
    timelineInfo.initialValue = 0u;

    auto semaphoreInfo = VulkanDetail::MakeVkStruct<VkSemaphoreCreateInfo>(VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO);
    semaphoreInfo.pNext = &timelineInfo;

    VkSemaphore semaphore = VK_NULL_HANDLE;
    const VkResult res = m_context.deviceDispatch.vkCreateSemaphore(m_context.device, &semaphoreInfo, m_context.allocationCallbacks, &semaphore);
    if(res != VK_SUCCESS || semaphore == VK_NULL_HANDLE){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to create host-signaled timeline semaphore: {}"), ResultToString(res));
        return MakeUnexpected(Failure{});
    }
    ScopeExit destroyOnThrow([this, &semaphore]()noexcept{
        if(semaphore != VK_NULL_HANDLE)
            m_context.deviceDispatch.vkDestroySemaphore(m_context.device, semaphore, m_context.allocationCallbacks);
    });

    const u32 slotIndex = static_cast<u32>(m_hostSignalSlots.size());
    m_hostSignalSlots.push_back(HostSignalSlot{ semaphore, 0u, 1u, true, false, false });
    semaphore = VK_NULL_HANDLE;
    destroyOnThrow.release();
    return GpuHostSignalToken{ 1u, slotIndex, m_deviceGeneration };
}

b8 Device::signalHostSignal(const GpuHostSignalToken& token)noexcept{
    if(!token.valid() || token.deviceGeneration != m_deviceGeneration)
        return false;

    b8 waitedByGpu = false;
    VkSemaphore semToDestroy = VK_NULL_HANDLE;
    {
        NothrowScopedLock lock(m_hostSignalMutex);
        if(token.slotIndex >= m_hostSignalSlots.size())
            return false;

        HostSignalSlot& slot = m_hostSignalSlots[token.slotIndex];
        if(!slot.inUse || slot.semaphore == VK_NULL_HANDLE || slot.targetValue != token.value)
            return false;

        if(isDeviceLost()){
            slot.inUse = false;
            return false;
        }

        auto signalInfo = VulkanDetail::MakeVkStruct<VkSemaphoreSignalInfo>(VK_STRUCTURE_TYPE_SEMAPHORE_SIGNAL_INFO);
        signalInfo.semaphore = slot.semaphore;
        signalInfo.value = token.value;
        const VkResult res = m_context.deviceDispatch.vkSignalSemaphore(m_context.device, &signalInfo);
        if(res == VK_SUCCESS){
            slot.signaledValue = token.value;
            slot.inUse = false;
            slot.waitedByGpu = false;
            slot.canceled = false;
            return true;
        }

        waitedByGpu = slot.waitedByGpu;
        slot.inUse = false;
        slot.canceled = true;
        if(!waitedByGpu){
            semToDestroy = slot.semaphore;
            slot.semaphore = VK_NULL_HANDLE;
        }
        if(res == VK_ERROR_DEVICE_LOST)
            markDeviceLost();
        NWB_LOGGER_WARNING(FOUNDATION_TEXT("Vulkan: Failed to signal host timeline semaphore: {}"), ResultToString(res));
    }
    if(semToDestroy != VK_NULL_HANDLE)
        m_context.deviceDispatch.vkDestroySemaphore(m_context.device, semToDestroy, m_context.allocationCallbacks);
    return false;
}

void Device::cancelHostSignal(const GpuHostSignalToken& token)noexcept{
    if(!token.valid() || token.deviceGeneration != m_deviceGeneration)
        return;

    b8 waitedByGpu = false;
    VkSemaphore semToDestroy = VK_NULL_HANDLE;
    {
        NothrowScopedLock lock(m_hostSignalMutex);
        if(token.slotIndex >= m_hostSignalSlots.size())
            return;

        HostSignalSlot& slot = m_hostSignalSlots[token.slotIndex];
        if(!slot.inUse || slot.semaphore == VK_NULL_HANDLE || slot.targetValue != token.value)
            return;

        waitedByGpu = slot.waitedByGpu;
        slot.inUse = false;
        slot.waitedByGpu = false;
        slot.canceled = true;
        if(!waitedByGpu){
            semToDestroy = slot.semaphore;
            slot.semaphore = VK_NULL_HANDLE;
        }
    }
    if(semToDestroy != VK_NULL_HANDLE)
        m_context.deviceDispatch.vkDestroySemaphore(m_context.device, semToDestroy, m_context.allocationCallbacks);
    if(waitedByGpu){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Canceled CPU task while GPU submission is waiting on host signal"));
        markDeviceLost();
    }
}

b8 Device::isHostSignalSignaled(const GpuHostSignalToken& token)const noexcept{
    if(!token.valid() || token.deviceGeneration != m_deviceGeneration)
        return false;

    NothrowScopedLock lock(m_hostSignalMutex);
    if(token.slotIndex >= m_hostSignalSlots.size())
        return false;
    const HostSignalSlot& slot = m_hostSignalSlots[token.slotIndex];
    return slot.semaphore != VK_NULL_HANDLE && slot.signaledValue >= token.value;
}

Expected<Optional<GpuHostSignalToken>> Device::createHostSignalForCpuTask(const CpuTaskHandle cpuTask){
    if(!cpuTask.valid() || cpuTask.domainIdentity != m_context.cpuScheduler.domainIdentity() || isDeviceLost() || m_lifecycleDestructionPrepared.load(MemoryOrder::acquire) || !m_hostSignalBridgeAnchor)
        return MakeUnexpected(Failure{});

    const CpuTaskStatus::Enum initialStatus = m_context.cpuScheduler.queryStatus(cpuTask);
    if(initialStatus == CpuTaskStatus::Invalid || initialStatus == CpuTaskStatus::Canceled)
        return MakeUnexpected(Failure{});
    if(initialStatus == CpuTaskStatus::Completed)
        return Optional<GpuHostSignalToken>{};

    auto hostSignal = allocateHostSignal();
    if(!hostSignal)
        return MakeUnexpected(Failure{});

    struct HostSignalBridgeTask final{
        RefCountPtr<RefCounter<HostSignalBridgeAnchor>> anchor;
        GpuHostSignalToken token;

        HostSignalBridgeTask(const RefCountPtr<RefCounter<HostSignalBridgeAnchor>>& inAnchor, const GpuHostSignalToken inToken)noexcept
            : anchor(inAnchor)
            , token(inToken)
        {}
        HostSignalBridgeTask(const HostSignalBridgeTask&) = delete;
        HostSignalBridgeTask(HostSignalBridgeTask&& other)noexcept
            : anchor(Move(other.anchor))
            , token(other.token)
        {
            other.token = {};
        }
        ~HostSignalBridgeTask()noexcept{
            complete(false);
        }

        HostSignalBridgeTask& operator=(const HostSignalBridgeTask&) = delete;

        HostSignalBridgeTask& operator=(HostSignalBridgeTask&& other)noexcept{
            if(this != &other){
                complete(false);
                anchor = Move(other.anchor);
                token = other.token;
                other.token = {};
            }
            return *this;
        }

        void operator()()noexcept{
            complete(true);
        }

        void complete(const b8 executed)noexcept{
            if(!anchor)
                return;
            {
                NothrowScopedLock lock(anchor->mutex);
                if(anchor->device){
                    if(executed){
                        if(!anchor->device->signalHostSignal(token))
                            NWB_LOGGER_WARNING(FOUNDATION_TEXT("Vulkan: Failed to signal host signal for bridged CPU task"));
                    }
                    else
                        anchor->device->cancelHostSignal(token);
                }
            }
            anchor.reset();
            token = {};
        }
    };

    const CpuTaskOptions bridgeOptions{
        .cost = CpuTaskCost::Light,
        .priority = CpuTaskPriority::Critical,
        .target = CpuTaskTarget::Worker,
    };
    const auto bridgeAdmission = m_context.cpuScheduler.submitDetached(HostSignalBridgeTask(m_hostSignalBridgeAnchor, *hostSignal), bridgeOptions, &cpuTask, 1u);
    if(!bridgeAdmission)
        return MakeUnexpected(Failure{});

    if(m_context.cpuScheduler.queryStatus(cpuTask) == CpuTaskStatus::Canceled)
        return MakeUnexpected(Failure{});

    return Optional<GpuHostSignalToken>(*hostSignal);
}

b8 Device::attachSubmissionCompletionTask(const QueueSubmissionToken& token, const CpuTaskHandle externalHandle){
    if(!externalHandle.valid() || externalHandle.domainIdentity != m_context.cpuScheduler.domainIdentity())
        return false;

    if(!token.valid())
        return m_context.cpuScheduler.completeExternalTask(externalHandle, false);

    if(!matchesPhysicalQueueIdentity(token.queue, token.physicalQueueIndex, token.deviceGeneration))
        return false;

    if(isSubmissionTokenComplete(token))
        return m_context.cpuScheduler.completeExternalTask(externalHandle, false);

    b8 watcherRejected = false;
    b8 alreadyObservedComplete = false;
    {
        ScopedLock lock(m_completionWatcherMutex);
        if(m_completionWatcherStopping || m_completionWatcherFaulted || m_lifecycleDestructionPrepared.load(MemoryOrder::acquire) || requiresRecreation())
            watcherRejected = true;
        else if(isQueueSubmissionObservedComplete(token))
            alreadyObservedComplete = true;
        else if(!ensureCompletionWatcherStartedLocked())
            watcherRejected = true;
        else{
            auto& entries = m_completionWatcherEntries[token.physicalQueueIndex];
            u64 previousMin = Limit<u64>::s_Max;
            for(const PendingCompletionEntry& entry : entries)
                previousMin = Min(previousMin, entry.value);

            entries.push_back(PendingCompletionEntry{ token.value, token.deviceGeneration, externalHandle });
            if(token.value < previousMin && m_completionWatcherWakeSemaphore != VK_NULL_HANDLE){
                ++m_completionWatcherWakeSignalValue;
                auto signalInfo = VulkanDetail::MakeVkStruct<VkSemaphoreSignalInfo>(VK_STRUCTURE_TYPE_SEMAPHORE_SIGNAL_INFO);
                signalInfo.semaphore = m_completionWatcherWakeSemaphore;
                signalInfo.value = m_completionWatcherWakeSignalValue;
                const VkResult wakeRes = m_context.deviceDispatch.vkSignalSemaphore(m_context.device, &signalInfo);
                if(wakeRes != VK_SUCCESS)
                    NWB_LOGGER_WARNING(FOUNDATION_TEXT("Vulkan: Failed to signal completion watcher wake semaphore: {}"), ResultToString(wakeRes));
            }
        }
    }

    if(alreadyObservedComplete)
        return m_context.cpuScheduler.completeExternalTask(externalHandle, false);
    if(watcherRejected){
        if(!m_context.cpuScheduler.completeExternalTask(externalHandle, true))
            NWB_LOGGER_WARNING(FOUNDATION_TEXT("Vulkan: Failed to cancel completion watcher external task after rejection"));
        return false;
    }
    return true;
}

Expected<CpuTaskHandle, CpuTaskAdmissionError::Enum> Device::createSubmissionCompletionTask(const QueueSubmissionToken& token, CpuTaskScope* const scope){
    auto external = m_context.cpuScheduler.createExternalTask(scope);
    if(!external)
        return MakeUnexpected(external.error());

    if(!attachSubmissionCompletionTask(token, *external)){
        if(!m_context.cpuScheduler.completeExternalTask(*external, true))
            NWB_LOGGER_WARNING(FOUNDATION_TEXT("Vulkan: Failed to cancel unattached submission completion task"));
        return MakeUnexpected(CpuTaskAdmissionError::InvalidDependencies);
    }
    return *external;
}

b8 Device::appendHostSignalWaits(const Span<const GpuHostSignalToken> hostSignals, const usize waitOffset, GraphicsVector<Queue::SubmissionWait>& localWaits){
    if(hostSignals.empty())
        return true;

    ScopedLock lock(m_hostSignalMutex);
    for(const GpuHostSignalToken& token : hostSignals){
        if(!token.valid() || token.deviceGeneration != m_deviceGeneration || token.slotIndex >= m_hostSignalSlots.size())
            return false;

        HostSignalSlot& slot = m_hostSignalSlots[token.slotIndex];
        if(slot.semaphore == VK_NULL_HANDLE || slot.canceled || token.value > slot.targetValue)
            return false;
        if(slot.signaledValue >= token.value)
            continue;

        slot.waitedByGpu = true;
        b8 merged = false;
        for(usize w = waitOffset; w < localWaits.size(); ++w){
            Queue::SubmissionWait& wait = localWaits[w];
            if(wait.semaphore != slot.semaphore)
                continue;
            wait.value = Max(wait.value, token.value);
            merged = true;
            break;
        }
        if(!merged)
            localWaits.push_back(Queue::SubmissionWait{ slot.semaphore, token.value });
    }
    return true;
}

void Device::detachHostSignalBridgeAnchor()noexcept{
    if(!m_hostSignalBridgeAnchor)
        return;
    NothrowScopedLock lock(m_hostSignalBridgeAnchor->mutex);
    m_hostSignalBridgeAnchor->device = nullptr;
}

void Device::destroyHostSignalSlots()noexcept{
    NothrowScopedLock lock(m_hostSignalMutex);
    for(HostSignalSlot& slot : m_hostSignalSlots){
        if(slot.semaphore != VK_NULL_HANDLE){
            m_context.deviceDispatch.vkDestroySemaphore(m_context.device, slot.semaphore, m_context.allocationCallbacks);
            slot.semaphore = VK_NULL_HANDLE;
        }
        slot.inUse = false;
    }
    m_hostSignalSlots.clear();
}

b8 Device::ensureCompletionWatcherStartedLocked(){
    if(m_completionWatcherStarted)
        return true;
    if(!m_queueRegistryReady || m_completionWatcherStopping || requiresRecreation() || m_physicalQueues.empty())
        return false;

    if(m_completionWatcherWakeSemaphore == VK_NULL_HANDLE){
        auto timelineInfo = VulkanDetail::MakeVkStruct<VkSemaphoreTypeCreateInfo>(VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO);
        timelineInfo.semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE;
        timelineInfo.initialValue = m_completionWatcherWakeSignalValue;

        auto semaphoreInfo = VulkanDetail::MakeVkStruct<VkSemaphoreCreateInfo>(VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO);
        semaphoreInfo.pNext = &timelineInfo;

        const VkResult res = m_context.deviceDispatch.vkCreateSemaphore(m_context.device, &semaphoreInfo, m_context.allocationCallbacks, &m_completionWatcherWakeSemaphore);
        if(res != VK_SUCCESS || m_completionWatcherWakeSemaphore == VK_NULL_HANDLE){
            m_completionWatcherWakeSemaphore = VK_NULL_HANDLE;
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to create completion watcher timeline semaphore: {}"), ResultToString(res));
            return false;
        }
    }

    m_completionWatcherEntries.clear();
    m_completionWatcherEntries.reserve(m_physicalQueues.size());
    for(usize idx = 0u; idx < m_physicalQueues.size(); ++idx)
        m_completionWatcherEntries.emplace_back(m_context.objectArena);

    m_completionWatcherWaitSemaphores.reserve(m_physicalQueues.size() + 1u);
    m_completionWatcherWaitValues.reserve(m_physicalQueues.size() + 1u);
    m_completionWatcherWaitQueues.reserve(m_physicalQueues.size());

    m_completionWatcherStarted = true;
    m_completionWatcherThread = JoiningThread([this](){
        completionWatcherLoop();
    });
    return true;
}

void Device::drainCompletionWatcherForQueue(const u16 physicalQueueIndex, const u64 completedValue)noexcept{
    for(;;){
        Array<CpuTaskHandle, 64u> batch{};
        usize batchCount = 0u;
        {
            NothrowScopedLock lock(m_completionWatcherMutex);
            if(!m_completionWatcherStarted || physicalQueueIndex >= m_completionWatcherEntries.size())
                return;

            auto& entries = m_completionWatcherEntries[physicalQueueIndex];
            for(usize idx = entries.size(); idx > 0u && batchCount < batch.size(); --idx){
                const PendingCompletionEntry& entry = entries[idx - 1u];
                if(entry.value <= completedValue){
                    batch[batchCount++] = entry.externalHandle;
                    entries[idx - 1u] = entries.back();
                    entries.pop_back();
                }
            }
        }

        if(batchCount == 0u)
            return;
        for(usize idx = 0u; idx < batchCount; ++idx){
            if(!m_context.cpuScheduler.completeExternalTask(batch[idx], false))
                NWB_LOGGER_WARNING(FOUNDATION_TEXT("Vulkan: Failed to complete drained watcher external task"));
        }
    }
}

void Device::completionWatcherLoop()noexcept{
    const auto drainAllCanceled = [this]()noexcept{
        for(;;){
            Array<CpuTaskHandle, 64u> batch{};
            usize batchCount = 0u;
            {
                NothrowScopedLock lock(m_completionWatcherMutex);
                for(auto& queueEntries : m_completionWatcherEntries){
                    while(!queueEntries.empty() && batchCount < batch.size()){
                        batch[batchCount++] = queueEntries.back().externalHandle;
                        queueEntries.pop_back();
                    }
                    if(batchCount == batch.size())
                        break;
                }
            }
            if(batchCount == 0u)
                return;
            for(usize idx = 0u; idx < batchCount; ++idx){
                if(!m_context.cpuScheduler.completeExternalTask(batch[idx], true))
                    NWB_LOGGER_WARNING(FOUNDATION_TEXT("Vulkan: Failed to cancel watcher external task during shutdown"));
            }
        }
    };

    for(;;){
        m_completionWatcherWaitSemaphores.clear();
        m_completionWatcherWaitValues.clear();
        m_completionWatcherWaitQueues.clear();
        b8 stopping = false;
        u64 targetWakeValue = 0u;
        {
            NothrowScopedLock lock(m_completionWatcherMutex);
            stopping = m_completionWatcherStopping || requiresRecreation();
            if(!stopping){
                targetWakeValue = m_completionWatcherWakeSignalValue + 1u;
                m_completionWatcherWaitSemaphores.push_back(m_completionWatcherWakeSemaphore);
                m_completionWatcherWaitValues.push_back(targetWakeValue);

                const usize queueCount = Min(m_completionWatcherEntries.size(), m_physicalQueues.size());
                for(usize qIdx = 0u; qIdx < queueCount; ++qIdx){
                    const auto& entries = m_completionWatcherEntries[qIdx];
                    if(entries.empty())
                        continue;

                    const VkSemaphore trackingSemaphore = m_physicalQueues[qIdx]->m_trackingSemaphore;
                    if(trackingSemaphore == VK_NULL_HANDLE)
                        continue;

                    u64 minValue = Limit<u64>::s_Max;
                    for(const PendingCompletionEntry& entry : entries)
                        minValue = Min(minValue, entry.value);

                    m_completionWatcherWaitSemaphores.push_back(trackingSemaphore);
                    m_completionWatcherWaitValues.push_back(minValue);
                    m_completionWatcherWaitQueues.push_back(static_cast<u16>(qIdx));
                }
            }
        }

        if(stopping){
            drainAllCanceled();
            return;
        }
        if(m_completionWatcherWaitSemaphores.empty())
            return;

        auto waitInfo = VulkanDetail::MakeVkStruct<VkSemaphoreWaitInfo>(VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO);
        waitInfo.flags = VK_SEMAPHORE_WAIT_ANY_BIT;
        waitInfo.semaphoreCount = static_cast<u32>(m_completionWatcherWaitSemaphores.size());
        waitInfo.pSemaphores = m_completionWatcherWaitSemaphores.data();
        waitInfo.pValues = m_completionWatcherWaitValues.data();

        static constexpr u64 s_WatcherWaitTimeoutNs = 100000000ull;
        const VkResult waitResult = m_context.deviceDispatch.vkWaitSemaphores(m_context.device, &waitInfo, s_WatcherWaitTimeoutNs);
        if(waitResult == VK_TIMEOUT)
            continue;
        if(waitResult != VK_SUCCESS){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Completion watcher wait failed: {}"), ResultToString(waitResult));
            {
                NothrowScopedLock lock(m_completionWatcherMutex);
                m_completionWatcherFaulted = true;
            }
            if(waitResult == VK_ERROR_DEVICE_LOST)
                markDeviceLost();
            drainAllCanceled();
            return;
        }

        for(const u16 qIdx : m_completionWatcherWaitQueues){
            const auto completed = queueGetCompletedInstance(GpuPhysicalQueueId{ qIdx, m_deviceGeneration });
            if(completed)
                drainCompletionWatcherForQueue(qIdx, *completed);
            else if(requiresRecreation())
                break;
        }
    }
}

void Device::shutdownCompletionWatcher()noexcept{
    JoiningThread threadToJoin;
    {
        NothrowScopedLock lock(m_completionWatcherMutex);
        m_completionWatcherStopping = true;
        if(m_completionWatcherStarted && m_completionWatcherWakeSemaphore != VK_NULL_HANDLE){
            ++m_completionWatcherWakeSignalValue;
            auto signalInfo = VulkanDetail::MakeVkStruct<VkSemaphoreSignalInfo>(VK_STRUCTURE_TYPE_SEMAPHORE_SIGNAL_INFO);
            signalInfo.semaphore = m_completionWatcherWakeSemaphore;
            signalInfo.value = m_completionWatcherWakeSignalValue;
            const VkResult wakeRes = m_context.deviceDispatch.vkSignalSemaphore(m_context.device, &signalInfo);
            if(wakeRes != VK_SUCCESS)
                NWB_LOGGER_WARNING(FOUNDATION_TEXT("Vulkan: Failed to wake completion watcher during shutdown: {}"), ResultToString(wakeRes));
        }
        if(m_completionWatcherThread.joinable())
            threadToJoin = Move(m_completionWatcherThread);
        m_completionWatcherStarted = false;
    }

    if(threadToJoin.joinable())
        threadToJoin.join();

    if(m_completionWatcherWakeSemaphore != VK_NULL_HANDLE){
        m_context.deviceDispatch.vkDestroySemaphore(m_context.device, m_completionWatcherWakeSemaphore, m_context.allocationCallbacks);
        m_completionWatcherWakeSemaphore = VK_NULL_HANDLE;
    }

    for(;;){
        Array<CpuTaskHandle, 64u> batch{};
        usize batchCount = 0u;
        {
            NothrowScopedLock lock(m_completionWatcherMutex);
            for(auto& queueEntries : m_completionWatcherEntries){
                while(!queueEntries.empty() && batchCount < batch.size()){
                    batch[batchCount++] = queueEntries.back().externalHandle;
                    queueEntries.pop_back();
                }
                if(batchCount == batch.size())
                    break;
            }
            if(batchCount == 0u){
                m_completionWatcherEntries.clear();
                m_completionWatcherWaitSemaphores.clear();
                m_completionWatcherWaitValues.clear();
                m_completionWatcherWaitQueues.clear();
            }
        }
        if(batchCount == 0u)
            return;
        for(usize idx = 0u; idx < batchCount; ++idx){
            if(!m_context.cpuScheduler.completeExternalTask(batch[idx], true))
                NWB_LOGGER_WARNING(FOUNDATION_TEXT("Vulkan: Failed to cancel residual watcher external task"));
        }
    }
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

