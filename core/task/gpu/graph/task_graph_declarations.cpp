// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "task_graph.h"
#include <core/task/gpu/runtime/packet_runtime.h>

#include <core/common/log.h>

#include <global/atomic.h>
#include <global/atomic_identity.h>
#include <global/exception.h>
#include <global/scope_exit.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_gpu_task_graph_declarations{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


static Atomic<u64>& NextGenerationCounter()noexcept{
    static Atomic<u64> s_NextGeneration{ 1u };
    return s_NextGeneration;
}

struct BarrierGraphTask{
    struct Payload{
        GpuTaskCommandRequirements commands;
    };

    [[nodiscard]] static GpuTaskCommandRequirements CommandRequirements(const Payload& payload)noexcept{
        return payload.commands;
    }

    [[nodiscard]] static b8 Record([[maybe_unused]] const Payload& payload, [[maybe_unused]] const GpuTaskRecordContext& context, [[maybe_unused]] CommandList& commandList)noexcept{
        return true;
    }
};

struct HookedBarrierGraphTask{
    struct Payload{
        GpuTaskCommandRequirements commands;
        GpuTaskLifecycleHooks hooks;
    };

    [[nodiscard]] static GpuTaskCommandRequirements CommandRequirements(const Payload& payload)noexcept{
        return payload.commands;
    }

    [[nodiscard]] static b8 Record(const Payload& payload, const GpuTaskRecordContext& context, CommandList& commandList){
        if(payload.hooks.record)
            return payload.hooks.record(commandList, context);
        return true;
    }

    static void Accepted(Payload& payload, const QueueSubmissionToken& token){
        if(payload.hooks.accepted)
            payload.hooks.accepted(token);
    }

    static void Discarded(Payload& payload){
        if(payload.hooks.discarded)
            payload.hooks.discarded();
    }
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


u64 GpuTaskGraph::AllocateGeneration()noexcept{
    const u64 identity = TryNextAtomicIdentity(__hidden_gpu_task_graph_declarations::NextGenerationCounter());
    if(identity == 0u)
        FOUNDATION_FATAL_ASSERT_MSG(false, "GPU task graph generation identity space is exhausted");
    return identity;
}

u64 GpuTaskGraph::AllocateGenerationBlock(const u64 count)noexcept{
    if(count <= 1u)
        return AllocateGeneration();
    Atomic<u64>& nextIdentity = __hidden_gpu_task_graph_declarations::NextGenerationCounter();
    u64 identity = nextIdentity.load(MemoryOrder::relaxed);
    while(identity != 0u && identity <= Limit<u64>::s_Max - count){
        if(nextIdentity.compare_exchange_weak(identity, identity + count, MemoryOrder::relaxed, MemoryOrder::relaxed))
            return identity;
    }
    FOUNDATION_FATAL_ASSERT_MSG(false, "GPU task graph generation identity space is exhausted");
    return 0u;
}

GpuTaskGraph::~GpuTaskGraph()noexcept(false){
    ScopeExit destroyReusableResources([this]()noexcept{
        destroyReusableStateSnapshots();
        for(const TaskPayloadPoolBlock& block : m_payloadPoolBlocks){
            if(block.data)
                m_arena.deallocate(block.data, s_PayloadPoolMaxAlign, block.size);
        }
        m_payloadPoolBlocks.clear();
    });
    ResetCompletionScope resetCompletion(*this);
    b8 teardownValid = true;
    {
        NothrowScopedLock lock(m_lifecycleMutex);
        teardownValid = m_activeDiscardNotificationCount == 0u
            && m_activePacketRecordingClaimCount.load(MemoryOrder::acquire) == 0u
            && m_activeRecordingPreparationSerial == 0u
            && m_submissionBindingState != SubmissionBindingState::Active
            && m_submissionBindingState != SubmissionBindingState::ExceptionClosing
        ;
        if(teardownValid)
            teardownValid = tryBeginTeardownWithinLock();
        if(teardownValid){
            for(const GpuTaskNode& task : m_tasks){
                const TaskLifecycleState::Enum state = task.lifecycleState();
                if(state == TaskLifecycleState::Recording || state == TaskLifecycleState::Submitting || state == TaskLifecycleState::Accepting)
                    teardownValid = false;
            }
            if(teardownValid)
                resetCompletion.activateWithinLock();
            else
                m_declarationAdmissionState.fetch_and(~s_AdmissionTeardownBit, MemoryOrder::acq_rel);
        }
    }
    FOUNDATION_FATAL_ASSERT_MSG(teardownValid, "GpuTaskGraph destruction requires in-flight task work to resolve first");

    cancelPendingTaskCompletionBindings();

    const b8 taskPayloadsDestroyed = UncaughtExceptionCount() != 0 ? destroyTaskPayloadsWithoutCallbacks() : destroyTaskPayloads();
    if(!taskPayloadsDestroyed)
        FOUNDATION_FATAL_ASSERT_MSG(false, "GpuTaskGraph destruction requires in-flight task work to resolve first");
    resetCompletion.markPayloadsDestroyed();
    resetCompletion.complete();
}


Expected<GpuTaskId> GpuTaskGraph::addTask(const GpuTaskDesc& desc, const GpuTaskCommandRequirements& commands){
    DeclarationMutationScope mutation(*this);
    if(!mutation.valid())
        return MakeUnexpected(Failure{});
    return appendTaskWithinMutation(desc, commands, nullptr, nullptr, nullptr, nullptr, 0u, mutation, nullptr);
}

Expected<GpuTaskId> GpuTaskGraph::addBarrierTask(const GpuTaskDesc& desc, const GpuTaskCommandRequirements& commands){
    return addTask<__hidden_gpu_task_graph_declarations::BarrierGraphTask>(
        desc,
        __hidden_gpu_task_graph_declarations::BarrierGraphTask::Payload{ commands }
    );
}

Expected<GpuTaskId> GpuTaskGraph::addBarrierTask(const GpuTaskDesc& desc, const GpuTaskCommandRequirements& commands, GpuTaskLifecycleHooks hooks){
    return addTask<__hidden_gpu_task_graph_declarations::HookedBarrierGraphTask>(
        desc,
        __hidden_gpu_task_graph_declarations::HookedBarrierGraphTask::Payload{ commands, Move(hooks) }
    );
}

b8 GpuTaskGraph::setNormalExecutionPrelude(const GpuTaskId& task){
    DeclarationMutationScope mutation(*this);
    if(!mutation.valid() || m_normalExecutionPrelude.valid() || !validTask(task) || task.index != 0u || m_tasks.size() != 1u)
        return false;

    const GpuTaskNode& prelude = m_tasks[0u];
    if(
        !prelude.commands.requiresPrimaryGraphicsQueue
        || (static_cast<u8>(prelude.commands.requiredCapabilities) & static_cast<u8>(GpuQueueCapability::Graphics)) == 0u
        || prelude.commands.externalQueue.valid()
        || !prelude.scheduling.forceSubmissionBoundary
        || prelude.scheduling.allowPacketMerge
        || prelude.scheduling.joinsAcceptedQueueFrontier
        || prelude.scheduling.isRecoverySubmission
        || prelude.dependencyCount != 0u
        || prelude.externalDependencyCount != 0u
        || prelude.resourceUseCount != 0u
        || prelude.declaredResourceSetUseCount != 0u
        || prelude.resourceVersionUseCount != 0u
    )
        return false;

    m_normalExecutionPrelude = task;
    bumpDeclarationRevision();
    return true;
}

b8 GpuTaskGraph::bindTaskCompletion(const GpuTaskId task, const CpuTaskHandle completionTask, CpuTaskScheduler& cpuScheduler){
    if(!completionTask.valid() || completionTask.domainIdentity != cpuScheduler.domainIdentity())
        return false;

    DeclarationMutationScope mutation(*this);
    if(!mutation.valid() || !validTask(task))
        return false;

    CpuTaskScheduler::LifetimeAnchorHandle schedulerAnchor = cpuScheduler.lifetimeAnchor();
    if(!schedulerAnchor.valid())
        return false;

    NothrowScopedLock lock(m_lifecycleMutex);
    m_taskCompletionBindings.push_back(BoundTaskCompletion{
        .task = task,
        .completionTask = completionTask,
        .schedulerAnchor = Move(schedulerAnchor),
    });
    return true;
}

void GpuTaskGraph::takeTaskCompletionBindingsForPacketRange(
    const GpuCompiledGraph::ReadView& planAccess,
    const GpuSubmissionPacketRange& normalRange,
    Vector<GpuTaskGraphTaskCompletionBinding, Alloc::ScratchArena>& outBindings,
    CpuTaskScheduler& expectedScheduler
)noexcept{
    Alloc::ScratchArena scratch(s_DeclarationScratchArena);
    Vector<BoundTaskCompletion, Alloc::ScratchArena> taken(scratch);
    const usize rangeEnd = static_cast<usize>(normalRange.first.index) + normalRange.packetCount;
    {
        NothrowScopedLock lock(m_lifecycleMutex);
        if(m_taskCompletionBindings.empty())
            return;
        taken.reserve(m_taskCompletionBindings.size());
        usize keepCount = 0u;
        for(usize i = 0u; i < m_taskCompletionBindings.size(); ++i){
            BoundTaskCompletion& entry = m_taskCompletionBindings[i];
            const GpuCompiledTaskView taskView = planAccess.findTask(entry.task);
            const b8 inRange = taskView.valid()
                && taskView.plan->packet.valid()
                && taskView.plan->packet.index >= normalRange.first.index
                && static_cast<usize>(taskView.plan->packet.index) < rangeEnd;
            if(inRange){
                taken.push_back(Move(entry));
            }
            else{
                if(keepCount != i)
                    m_taskCompletionBindings[keepCount] = Move(entry);
                ++keepCount;
            }
        }
        m_taskCompletionBindings.erase(m_taskCompletionBindings.begin() + keepCount, m_taskCompletionBindings.end());
    }

    const u64 expectedDomainIdentity = expectedScheduler.domainIdentity();
    outBindings.reserve(outBindings.size() + taken.size());
    for(const BoundTaskCompletion& entry : taken){
        if(
            entry.schedulerAnchor.matchesScheduler(expectedScheduler)
            && entry.completionTask.valid()
            && entry.completionTask.domainIdentity == expectedDomainIdentity
        ){
            outBindings.push_back(GpuTaskGraphTaskCompletionBinding{ .task = entry.task, .completionTask = entry.completionTask });
        }
        else{
            if(!entry.schedulerAnchor.tryCompleteExternalTask(entry.completionTask, true))
                NWB_LOGGER_WARNING(FOUNDATION_TEXT("GpuTaskGraph: Failed to cancel orphaned task completion binding"));
        }
    }
}

void GpuTaskGraph::CompleteCanceledTaskCompletionBindings(const Span<const BoundTaskCompletion> bindings)noexcept{
    for(const BoundTaskCompletion& entry : bindings){
        if(!entry.schedulerAnchor.tryCompleteExternalTask(entry.completionTask, true))
            NWB_LOGGER_WARNING(FOUNDATION_TEXT("GpuTaskGraph: Failed to cancel pending task completion binding"));
    }
}

void GpuTaskGraph::cancelPendingTaskCompletionBindings()noexcept{
    GraphicsVector<BoundTaskCompletion> pending(m_taskCompletionBindings.get_allocator());
    {
        NothrowScopedLock lock(m_lifecycleMutex);
        pending.swap(m_taskCompletionBindings);
    }
    CompleteCanceledTaskCompletionBindings(Span<const BoundTaskCompletion>(pending.data(), pending.size()));
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

