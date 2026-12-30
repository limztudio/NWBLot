// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "scheduler.h"

#include <core/task/gpu/graph/persistent_state_tracker.h>
#include <core/common/log.h>
#include <core/graphics/backend_selection/backend.h>

#include <global/arena_object.h>
#include <global/exception.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


GpuTaskScheduler::DeviceOperation::DeviceOperation(const GpuTaskScheduler& scheduler)noexcept
    : m_scheduler(scheduler)
{
    u32 state = m_scheduler.m_deviceLifecycleState.load(MemoryOrder::acquire);
    while((state & s_DeviceAttachedBit) != 0u){
        FOUNDATION_FATAL_ASSERT_MSG((state & s_DeviceActiveOpMask) < s_DeviceActiveOpMask, "GPU task scheduler active device operation count overflowed");
        if(m_scheduler.m_deviceLifecycleState.compare_exchange_weak(state, state + 1u, MemoryOrder::acq_rel, MemoryOrder::acquire)){
            m_admitted = true;
            return;
        }
    }
}

GpuTaskScheduler::DeviceOperation::~DeviceOperation()noexcept{
    if(!m_admitted)
        return;

    const u32 previous = m_scheduler.m_deviceLifecycleState.fetch_sub(1u, MemoryOrder::release);
    FOUNDATION_FATAL_ASSERT_MSG((previous & s_DeviceAttachedBit) != 0u && (previous & s_DeviceActiveOpMask) != 0u, "GPU task scheduler released an invalid device operation");
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


GpuTaskScheduler::GpuTaskScheduler(Device& device)noexcept{
    if(!attachDeviceLocked(device))
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("GpuTaskScheduler: Failed to attach device during construction"));
}

GpuTaskScheduler::~GpuTaskScheduler()noexcept{
    NothrowScopedLock lock(m_lifecycleMutex);

    if(!m_device)
        return;
    const u32 activeState = m_deviceLifecycleState.exchange(0u, MemoryOrder::acq_rel);
    FOUNDATION_FATAL_ASSERT_MSG((activeState & s_DeviceActiveOpMask) == 0u, "GPU task scheduler destruction requires active device operations to resolve first");
    m_device->setResourceDestructionObserver(nullptr, nullptr);
    DestroyArenaObjectNoexcept(*m_persistentStateArena, m_persistentStateTracker);
    m_persistentStateTracker = nullptr;
    m_persistentStateArena = nullptr;
    m_device = nullptr;
}

b8 GpuTaskScheduler::attachDevice(Device& device)noexcept{
    NothrowScopedLock lock(m_lifecycleMutex);
    return attachDeviceLocked(device);
}

b8 GpuTaskScheduler::detachDevice(Device& device)noexcept{
    NothrowScopedLock lock(m_lifecycleMutex);

    if(m_device != &device)
        return false;
    u32 expected = s_DeviceAttachedBit;
    if(!m_deviceLifecycleState.compare_exchange_strong(expected, 0u, MemoryOrder::acq_rel, MemoryOrder::acquire))
        return false;
    device.setResourceDestructionObserver(nullptr, nullptr);
    DestroyArenaObjectNoexcept(*m_persistentStateArena, m_persistentStateTracker);
    m_persistentStateTracker = nullptr;
    m_persistentStateArena = nullptr;
    m_device = nullptr;
    return true;
}

b8 GpuTaskScheduler::isAttachedTo(const Device& device)const noexcept{
    NothrowScopedLock lock(m_lifecycleMutex);

    return m_device == &device;
}

b8 GpuTaskScheduler::isInitialized()const noexcept{
    NothrowScopedLock lock(m_lifecycleMutex);

    return m_device != nullptr;
}

b8 GpuTaskScheduler::wait()const{
    DeviceOperation operation(*this);

    return !operation.m_admitted || device().waitForIdle();
}

b8 GpuTaskScheduler::wait(const QueueSubmissionToken& token)const{
    DeviceOperation operation(*this);

    return operation.m_admitted && device().waitForSubmissionToken(token);
}

b8 GpuTaskScheduler::wait(const GpuGraphSubmissionTransaction& transaction)const{
    DeviceOperation operation(*this);
    if(!operation.m_admitted)
        return false;

    Alloc::ScratchArena scratchArena(Name("core/task/gpu/graph_wait"));
    Vector<QueueSubmissionToken, Alloc::ScratchArena> queueTokens(scratchArena);
    if(!transaction.copyLatestAcceptedQueueTokens(queueTokens))
        return false;
    for(const QueueSubmissionToken& token : queueTokens){
        if(token.valid() && !device().waitForSubmissionToken(token))
            return false;
    }
    return true;
}

Expected<CpuTaskHandle, CpuTaskAdmissionError::Enum> GpuTaskScheduler::createCompletionTask(const QueueSubmissionToken& token, CpuTaskScope* const scope)const{
    DeviceOperation operation(*this);
    if(!operation.m_admitted)
        return MakeUnexpected(CpuTaskAdmissionError::Aborting);
    if(scope && &scope->scheduler() != &device().getCpuScheduler())
        return MakeUnexpected(CpuTaskAdmissionError::ForeignDependency);

    return device().createSubmissionCompletionTask(token, scope);
}

Expected<CpuTaskHandle, CpuTaskAdmissionError::Enum> GpuTaskScheduler::createTaskCompletionTask(const GpuCompiledGraph::ReadView& planAccess, const GpuGraphSubmissionTransaction& transaction, const GpuTaskId task, CpuTaskScope* const scope)const{
    DeviceOperation operation(*this);
    if(!operation.m_admitted)
        return MakeUnexpected(CpuTaskAdmissionError::Aborting);
    if(scope && &scope->scheduler() != &device().getCpuScheduler())
        return MakeUnexpected(CpuTaskAdmissionError::ForeignDependency);

    const QueueSubmissionToken token = transaction.taskToken(planAccess, task);
    if(!token.valid())
        return MakeUnexpected(CpuTaskAdmissionError::InvalidDependencies);
    return device().createSubmissionCompletionTask(token, scope);
}

Expected<CpuTaskHandle, CpuTaskAdmissionError::Enum> GpuTaskScheduler::createGraphCompletionTask(const GpuGraphSubmissionTransaction& transaction, CpuTaskScope* const scope)const{
    DeviceOperation operation(*this);
    if(!operation.m_admitted)
        return MakeUnexpected(CpuTaskAdmissionError::Aborting);

    CpuTaskScheduler& cpuScheduler = device().getCpuScheduler();
    if(scope && &scope->scheduler() != &cpuScheduler)
        return MakeUnexpected(CpuTaskAdmissionError::ForeignDependency);

    Alloc::ScratchArena scratchArena(Name("core/task/gpu/graph_completion"));
    Vector<QueueSubmissionToken, Alloc::ScratchArena> queueTokens(scratchArena);
    if(!transaction.copyLatestAcceptedQueueTokens(queueTokens) || queueTokens.empty())
        return MakeUnexpected(CpuTaskAdmissionError::InvalidDependencies);

    if(queueTokens.size() == 1u)
        return device().createSubmissionCompletionTask(queueTokens[0u], scope);

    Vector<CpuTaskHandle, Alloc::ScratchArena> queueCompletionTasks(scratchArena);
    queueCompletionTasks.reserve(queueTokens.size());
    for(const QueueSubmissionToken& token : queueTokens){
        auto completion = device().createSubmissionCompletionTask(token, scope);
        if(!completion){
            for(const CpuTaskHandle handle : queueCompletionTasks){
                if(!cpuScheduler.completeExternalTask(handle, true))
                    NWB_LOGGER_WARNING(FOUNDATION_TEXT("GpuTaskScheduler: Failed to cancel queue completion task after admission failure"));
            }
            return MakeUnexpected(completion.error());
        }
        queueCompletionTasks.push_back(*completion);
    }

    const CpuTaskOptions fanInOptions{
        .cost = CpuTaskCost::Light,
        .priority = CpuTaskPriority::Critical,
        .target = CpuTaskTarget::Worker,
    };
    const auto fanInTask = scope
        ? scope->submit([]()noexcept{}, fanInOptions, queueCompletionTasks.data(), queueCompletionTasks.size())
        : cpuScheduler.submit([]()noexcept{}, fanInOptions, queueCompletionTasks.data(), queueCompletionTasks.size());
    if(!fanInTask){
        for(const CpuTaskHandle handle : queueCompletionTasks){
            if(!cpuScheduler.completeExternalTask(handle, true))
                NWB_LOGGER_WARNING(FOUNDATION_TEXT("GpuTaskScheduler: Failed to cancel queue completion task after fan-in submission failure"));
        }
        return MakeUnexpected(fanInTask.error());
    }
    return *fanInTask;
}

Device& GpuTaskScheduler::device()const noexcept{
    FOUNDATION_ASSERT(m_device);
    return *m_device;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


CpuTaskScheduler* GpuTaskScheduler::attachedCpuScheduler()const noexcept{
    DeviceOperation operation(*this);
    if(!operation.m_admitted)
        return nullptr;
    return &device().getCpuScheduler();
}

b8 GpuTaskScheduler::attachDeviceLocked(Device& device)noexcept{
    if(m_device)
        return m_device == &device;

    GraphicsArena& arena = device.m_context.objectArena;
    void* const storage = arena.allocate(alignof(GpuPersistentStateTracker), sizeof(GpuPersistentStateTracker));
    if(!storage)
        return false;

    GpuPersistentStateTracker* const tracker = new(storage) GpuPersistentStateTracker(arena, device.getDeviceGeneration());
    device.setResourceDestructionObserver(tracker, &GpuPersistentStateTracker::ResourceDestructionCallback);
    m_persistentStateTracker = tracker;
    m_persistentStateArena = &arena;
    m_device = &device;
    m_deviceLifecycleState.store(s_DeviceAttachedBit, MemoryOrder::release);
    return true;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

