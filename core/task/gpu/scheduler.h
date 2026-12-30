// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <core/task/gpu/runtime/packet_runtime.h>

#include <core/common/log.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class GpuTaskGraphAnalysis;
class GpuTaskGraphQueueAssignments;
class GpuPersistentStateTracker;
struct GpuTaskGraphCompileOptions;

namespace GpuTaskSubmissionDetail{
    struct TaskSubmissionBindings;
    class CpuTaskHostSignalCache;
    class TaskCompletionBindings;
};


class GpuTaskScheduler final : NoCopy{
private:
    class DeviceOperation final : NoCopy{
        friend class GpuTaskScheduler;


    public:
        explicit DeviceOperation(const GpuTaskScheduler& scheduler)noexcept;
        ~DeviceOperation()noexcept;


    private:
        const GpuTaskScheduler& m_scheduler;
        b8 m_admitted = false;
    };

    class PreparedTimingTicketsUnwindScope;
    class SubmittingPacketUnwindScope;
    struct BatchEntryState;
    class BatchEntryBuffer;
    class BatchOwnershipBuffer;
    class BatchPreparedTimingTicketsUnwindScope;
    class BatchSubmittingPacketsUnwindScope;

    class SubmissionAttemptExceptionFinalizer final : NoCopy{
    private:
        static thread_local SubmissionAttemptExceptionFinalizer* s_ActiveFinalizer;


    public:
        [[nodiscard]] static SubmissionAttemptExceptionFinalizer* ActiveFor(const GpuTaskGraph& graph, const GpuCompiledGraph& compiledGraph, const GpuRecordedGraph& recordedGraph, const GpuGraphSubmissionTransaction& transaction)noexcept;


    public:
        SubmissionAttemptExceptionFinalizer(GpuTaskGraph& graph, GpuGraphSubmissionTransaction& transaction, const GpuCompiledGraph& compiledGraph, const GpuRecordedGraph& recordedGraph)noexcept;
        ~SubmissionAttemptExceptionFinalizer()noexcept;


    public:
        void beginClosingWithinSubmissionOperation()noexcept;


    private:
        GpuTaskGraph& m_graph;
        const GpuCompiledGraph& m_compiledGraph;
        const GpuRecordedGraph& m_recordedGraph;
        GpuGraphSubmissionTransaction& m_transaction;
        SubmissionAttemptExceptionFinalizer* m_previousFinalizer = nullptr;
        SubmissionAttemptExceptionFinalizer* m_owner = nullptr;
        u64 m_recordingAttemptGeneration = 0u;
        GpuGraphSubmissionBinding m_submissionBinding;
        i32 m_uncaughtExceptionCount = 0;
        b8 m_installed = false;
        b8 m_armed = false;
    };

    class SubmissionAttemptExceptionScope final : NoCopy{
    public:
        SubmissionAttemptExceptionScope(const GpuCompiledGraph& compiledGraph, const GpuRecordedGraph& recordedGraph, GpuTaskGraph& graph, GpuGraphSubmissionTransaction& transaction, GpuSubmissionPacketId* outFailedPacket = nullptr)noexcept;
        ~SubmissionAttemptExceptionScope()noexcept;


    public:
        void setFailedPacket(GpuSubmissionPacketId packet)noexcept{ m_failedPacket = packet; }

        void complete()noexcept{ m_active = false; }


    private:
        SubmissionAttemptExceptionFinalizer* m_finalizer = nullptr;
        GpuSubmissionPacketId* m_outFailedPacket = nullptr;
        GpuSubmissionPacketId m_failedPacket;
        i32 m_uncaughtExceptionCount = 0;
        b8 m_active = true;
    };

    class CompositeSubmissionOperationScope final : NoCopy{
    public:
        CompositeSubmissionOperationScope(
            GpuTaskGraph& graph,
            GpuGraphSubmissionTransaction& transaction,
            const GpuCompiledGraph& compiledGraph,
            GpuRecordedGraph& recordedGraph,
            GpuSubmissionPacketId* outFailedPacket = nullptr
        )noexcept
            : m_exceptionFinalizer(graph, transaction, compiledGraph, recordedGraph)
            , m_planAccess(compiledGraph)
        {
            if(!m_planAccess.valid())
                return;
            m_artifactOperation.emplace(recordedGraph, GpuRecordedGraph::ArtifactOperationMode::Exclusive);
            if(!m_artifactOperation->valid())
                return;
            m_submissionOperation.emplace(transaction, GpuGraphSubmissionTransaction::SubmissionOperationMode::CompositeBarrier, &*m_artifactOperation);
            if(!m_submissionOperation->valid())
                return;
            m_exceptionScope.emplace(compiledGraph, recordedGraph, graph, transaction, outFailedPacket);
            m_valid = true;
        }


    public:
        [[nodiscard]] b8 valid()const noexcept{ return m_valid; }
        [[nodiscard]] const GpuCompiledGraph::ReadView& planAccess()const noexcept{ return m_planAccess; }
        [[nodiscard]] const GpuRecordedGraph::ArtifactOperation& artifactOperation()const noexcept{ return *m_artifactOperation; }

        void setFailedPacket(const GpuSubmissionPacketId packet)noexcept{ m_exceptionScope->setFailedPacket(packet); }


    private:
        SubmissionAttemptExceptionFinalizer m_exceptionFinalizer;
        GpuCompiledGraph::ReadView m_planAccess;
        Optional<GpuRecordedGraph::ArtifactOperation> m_artifactOperation;
        Optional<GpuGraphSubmissionTransaction::SubmissionOperation> m_submissionOperation;
        Optional<SubmissionAttemptExceptionScope> m_exceptionScope;
        b8 m_valid = false;
    };


private:
    static constexpr u32 s_DeviceAttachedBit = 1u << 31u;
    static constexpr u32 s_DeviceActiveOpMask = s_DeviceAttachedBit - 1u;


public:
    GpuTaskScheduler()noexcept = default;
    explicit GpuTaskScheduler(Device& device)noexcept;
    ~GpuTaskScheduler()noexcept;


public:
    [[nodiscard]] b8 attachDevice(Device& device)noexcept;
    [[nodiscard]] b8 detachDevice(Device& device)noexcept;
    [[nodiscard]] b8 isAttachedTo(const Device& device)const noexcept;
    [[nodiscard]] b8 isInitialized()const noexcept;
    [[nodiscard]] b8 wait()const;
    [[nodiscard]] b8 wait(const QueueSubmissionToken& token)const;
    [[nodiscard]] b8 wait(const GpuGraphSubmissionTransaction& transaction)const;
    [[nodiscard]] Expected<CpuTaskHandle, CpuTaskAdmissionError::Enum> createCompletionTask(const QueueSubmissionToken& token, CpuTaskScope* scope = nullptr)const;
    [[nodiscard]] Expected<CpuTaskHandle, CpuTaskAdmissionError::Enum> createTaskCompletionTask(const GpuCompiledGraph::ReadView& planAccess, const GpuGraphSubmissionTransaction& transaction, GpuTaskId task, CpuTaskScope* scope = nullptr)const;
    [[nodiscard]] Expected<CpuTaskHandle, CpuTaskAdmissionError::Enum> createGraphCompletionTask(const GpuGraphSubmissionTransaction& transaction, CpuTaskScope* scope = nullptr)const;

    template<typename Func>
    [[nodiscard]] Expected<CpuTaskHandle, CpuTaskAdmissionError::Enum> submitAfter(
        const QueueSubmissionToken& token,
        Func&& function,
        CpuTaskOptions options = {},
        CpuTaskScope* scope = nullptr
    )const{
        DeviceOperation operation(*this);
        if(!operation.m_admitted)
            return MakeUnexpected(CpuTaskAdmissionError::Aborting);
        CpuTaskScheduler* const cpuScheduler = attachedCpuScheduler();
        if(!cpuScheduler || (scope && &scope->scheduler() != cpuScheduler))
            return MakeUnexpected(CpuTaskAdmissionError::Aborting);
        const auto completion = createCompletionTask(token, scope);
        if(!completion)
            return MakeUnexpected(completion.error());
        const CpuTaskHandle dependency = *completion;
        const auto result = scope
            ? scope->submit(Forward<Func>(function), options, &dependency, 1u)
            : cpuScheduler->submit(Forward<Func>(function), options, &dependency, 1u);
        if(!result){
            if(!cpuScheduler->completeExternalTask(dependency, true))
                NWB_LOGGER_WARNING(FOUNDATION_TEXT("GpuTaskScheduler: Failed to cancel external task dependency after submission failure"));
            return MakeUnexpected(result.error());
        }
        return result;
    }


public:
    [[nodiscard]] b8 scheduleGraph(
        const GpuTaskGraph& graph, const GpuTaskGraphCompileOptions& options, GpuTaskGraphAnalysis& analysis,
        GpuTaskGraphQueueAssignments& assignments, GpuCompiledGraph& compiled, GpuRecordedGraph& recorded, GpuGraphSubmissionTransaction& transaction
    )const;
    [[nodiscard]] b8 executeGraph(
        const GpuTaskGraphNormalExecutionDesc& desc, GpuTaskGraph& graph,
        GpuCompiledGraph& compiled, GpuRecordedGraph& recorded, GpuGraphSubmissionTransaction& transaction
    )const;
    [[nodiscard]] b8 scheduleGraph(
        const GpuTaskGraph& graph,
        const GpuTaskGraphCompileOptions& compileOptions,
        Alloc::ScratchArena& scratchArena,
        GpuTaskGraphAnalysis& analysis,
        GpuTaskGraphQueueAssignments& assignments,
        GpuCompiledGraph& compiledGraph,
        GpuRecordedGraph& recordedGraph,
        GpuGraphSubmissionTransaction& transaction
    )const;
    [[nodiscard]] b8 executeGraph(
        const GpuTaskGraphNormalExecutionDesc& desc,
        Alloc::ScratchArena& scratchArena,
        GpuTaskGraph& graph,
        GpuCompiledGraph& compiledGraph,
        GpuRecordedGraph& recordedGraph,
        GpuGraphSubmissionTransaction& transaction,
        GpuTimingRecorder* timingRecorder,
        GpuSubmissionPacketId* outFailedPacket = nullptr
    )const;
    [[nodiscard]] b8 executeAcceptedFrontierTask(
        const GpuCompiledGraph& compiledGraph,
        GpuTaskId task,
        Alloc::ScratchArena& scratchArena,
        GpuTaskGraph& graph,
        GpuRecordedGraph& recordedGraph,
        GpuGraphSubmissionTransaction& transaction,
        GpuTimingRecorder* timingRecorder,
        GpuSubmissionPacketId* outFailedPacket = nullptr
    )const;
    [[nodiscard]] b8 executeTask(
        const GpuCompiledGraph& compiledGraph,
        GpuTaskId task,
        const GpuTaskGraphTaskAcceptedCallback* acceptedCallback,
        Alloc::ScratchArena& scratchArena,
        GpuTaskGraph& graph,
        GpuRecordedGraph& recordedGraph,
        GpuGraphSubmissionTransaction& transaction,
        GpuTimingRecorder* timingRecorder,
        GpuSubmissionPacketId* outFailedPacket = nullptr
    )const;

    [[nodiscard]] b8 executeGraphWithTiming(
        const GpuTaskGraphNormalExecutionDesc& desc,
        GpuTaskGraph& graph,
        GpuCompiledGraph& compiled,
        GpuRecordedGraph& recorded,
        GpuGraphSubmissionTransaction& transaction,
        GpuTimingRecorder& timing
    )const;
    [[nodiscard]] b8 executeAcceptedFrontierTask(
        const GpuCompiledGraph& compiled,
        GpuTaskId task,
        GpuTaskGraph& graph,
        GpuRecordedGraph& recorded,
        GpuGraphSubmissionTransaction& transaction,
        GpuTimingRecorder& timing
    )const;
    [[nodiscard]] b8 executeTask(
        const GpuCompiledGraph& compiled,
        GpuTaskId task,
        const GpuTaskGraphTaskAcceptedCallback& onAccepted,
        GpuTaskGraph& graph,
        GpuRecordedGraph& recorded,
        GpuGraphSubmissionTransaction& transaction,
        GpuTimingRecorder& timing
    )const;
    [[nodiscard]] b8 executeTask(
        const GpuCompiledGraph& compiled,
        GpuTaskId task,
        GpuTaskGraph& graph,
        GpuRecordedGraph& recorded,
        GpuGraphSubmissionTransaction& transaction,
        GpuTimingRecorder& timing
    )const;


private:
    [[nodiscard]] b8 compileGraph(
        const GpuTaskGraph& graph,
        const GpuTaskGraphCompileOptions& compileOptions,
        Alloc::ScratchArena& scratchArena,
        GpuTaskGraphAnalysis& analysis,
        GpuTaskGraphQueueAssignments& assignments,
        GpuCompiledGraph& compiledGraph,
        GpuRecordedGraph& recordedGraph,
        GpuGraphSubmissionTransaction& transaction
    )const;
    [[nodiscard]] b8 submitGraphWithinDeviceOperation(
        const GpuCompiledGraph& compiledGraph,
        const GpuNativePacketRecorder& recorder,
        const GpuTaskGraphNormalExecutionDesc& desc,
        Alloc::ScratchArena& scratchArena,
        GpuTaskGraph& graph,
        GpuRecordedGraph& recordedGraph,
        GpuGraphSubmissionTransaction& transaction,
        GpuSubmissionPacketId* outFailedPacket = nullptr
    )const;


private:
    [[nodiscard]] b8 recordAndSubmitAcceptedFrontierTask(
        const GpuCompiledGraph& compiledGraph,
        const GpuNativePacketRecorder& recorder,
        GpuTaskId task,
        Alloc::ScratchArena& scratchArena,
        GpuTaskGraph& graph,
        GpuRecordedGraph& recordedGraph,
        GpuGraphSubmissionTransaction& transaction,
        GpuSubmissionPacketId* outFailedPacket = nullptr
    )const;
    [[nodiscard]] b8 recordAndSubmitTask(
        const GpuCompiledGraph& compiledGraph,
        const GpuNativePacketRecorder& recorder,
        GpuTaskId task,
        const GpuTaskGraphTaskAcceptedCallback* acceptedCallback,
        Alloc::ScratchArena& scratchArena,
        GpuTaskGraph& graph,
        GpuRecordedGraph& recordedGraph,
        GpuGraphSubmissionTransaction& transaction,
        GpuSubmissionPacketId* outFailedPacket = nullptr
    )const;


private:
    template<typename Fn>
    [[nodiscard]] b8 executeWithinDeviceOperation(
        GpuTimingRecorder* timingRecorder,
        GpuSubmissionPacketId* outFailedPacket,
        Fn&& fn
    )const;

    [[nodiscard]] Device& device()const noexcept;
    [[nodiscard]] CpuTaskScheduler* attachedCpuScheduler()const noexcept;
    [[nodiscard]] b8 attachDeviceLocked(Device& device)noexcept;
    [[nodiscard]] b8 recordPacketRange(
        const GpuTaskGraph& graph,
        const GpuTaskGraph::DeclarationReadView& declarationAccess,
        const GpuCompiledGraph& compiledGraph,
        const GpuCompiledGraph::ReadView& planAccess,
        const GpuRecordedGraph::ArtifactOperation& artifactOperation,
        const GpuNativePacketRecorder& recorder,
        const GpuSubmissionPacketRange& range,
        CpuTaskScheduler* readyFrontierScheduler,
        Alloc::ScratchArena& scratchArena,
        GpuRecordedGraph& recordedGraph,
        GpuCommandIrCapture* commandIrCapture,
        GpuSubmissionPacketId* outFailedPacket
    )const;
    [[nodiscard]] b8 recordAndSubmitTaskWithinSubmissionOperation(
        const GpuCompiledGraph& compiledGraph,
        const GpuCompiledGraph::ReadView& planAccess,
        const GpuRecordedGraph::ArtifactOperation& artifactAccess,
        const GpuNativePacketRecorder& recorder,
        GpuTaskId task,
        const GpuTaskGraphTaskAcceptedCallback* acceptedCallback,
        Alloc::ScratchArena& scratchArena,
        GpuTaskGraph& graph,
        GpuRecordedGraph& recordedGraph,
        GpuGraphSubmissionTransaction& transaction,
        GpuSubmissionPacketId* outFailedPacket
    )const;
    [[nodiscard]] b8 prepareRecordingAttemptAndBindTransactionWithinSubmissionOperation(
        const GpuCompiledGraph& compiledGraph,
        GpuSubmissionPacketId packet,
        const GpuRecordedGraph::ArtifactOperation& artifactAccess,
        const GpuTaskGraph::DeclarationReadView& declarationAccess,
        const GpuCompiledGraph::ReadView& planAccess,
        GpuTimingRecorder* timingRecorder,
        GpuTaskGraph& graph,
        GpuRecordedGraph& recordedGraph,
        GpuGraphSubmissionTransaction& transaction
    )const;
    [[nodiscard]] b8 submitPacketRangeWithinSubmissionOperation(
        const GpuTaskGraph::DeclarationReadView& declarationAccess,
        const GpuCompiledGraph& compiledGraph,
        const GpuCompiledGraph::ReadView& planAccess,
        const GpuRecordedGraph& recordedGraph,
        const GpuRecordedGraph::ArtifactOperation& artifactOperation,
        const GpuSubmissionPacketRange& range,
        Span<const GpuTaskGraphTaskTimingTicket> taskTimingTickets,
        Span<const GpuTaskGraphTaskAcceptedCallback> taskAcceptedCallbacks,
        Span<const GpuTaskGraphTaskSubmissionHook> taskSubmissionHooks,
        GpuTaskSubmissionDetail::TaskCompletionBindings* taskCompletionBindings,
        Alloc::ScratchArena& scratchArena,
        GpuTaskGraph& graph,
        GpuGraphSubmissionTransaction& transaction,
        GpuSubmissionPacketId* outFailedPacket
    )const;
    [[nodiscard]] b8 submitPacketWithinSubmissionOperation(
        const GpuTaskGraph::DeclarationReadView& declarationAccess,
        const GpuCompiledGraph& compiledGraph,
        const GpuCompiledGraph::ReadView& planAccess,
        const GpuRecordedGraph& recordedGraph,
        const GpuRecordedGraph::ArtifactOperation& artifactAccess,
        const GpuSubmissionPacketId& packetID,
        Span<const NotNull<GpuTimingSubmissionTicket*>> timingTickets,
        const QueueSubmissionPreSubmitHook* preSubmitHook,
        const GpuTaskSubmissionDetail::TaskCallbackBindings<GpuTaskGraphTaskAcceptedCallback>& taskAcceptedCallbacks,
        GpuTaskSubmissionDetail::CpuTaskHostSignalCache& cpuHostSignalCache,
        GpuTaskSubmissionDetail::TaskCompletionBindings* taskCompletionBindings,
        Alloc::ScratchArena& scratchArena,
        GpuTaskGraph& graph,
        GpuGraphSubmissionTransaction& transaction
    )const;
    [[nodiscard]] b8 submitPacketBatchWithinSubmissionOperation(
        const GpuTaskGraph::DeclarationReadView& declarationAccess,
        const GpuCompiledGraph& compiledGraph,
        const GpuCompiledGraph::ReadView& planAccess,
        const GpuRecordedGraph& recordedGraph,
        const GpuRecordedGraph::ArtifactOperation& artifactAccess,
        usize batchStart,
        usize batchEnd,
        const GpuPhysicalQueueId& batchQueue,
        const GpuTaskSubmissionDetail::TaskSubmissionBindings& bindings,
        const GpuTaskSubmissionDetail::TaskCallbackBindings<GpuTaskGraphTaskAcceptedCallback>& taskAcceptedCallbacks,
        b8 packetsValidatedReady,
        GpuTaskSubmissionDetail::CpuTaskHostSignalCache& cpuHostSignalCache,
        GpuTaskSubmissionDetail::TaskCompletionBindings* taskCompletionBindings,
        Alloc::ScratchArena& scratchArena,
        GpuTaskGraph& graph,
        GpuGraphSubmissionTransaction& transaction,
        GpuSubmissionPacketId* outFailedPacket
    )const;


private:
    Device* m_device = nullptr;
    GpuPersistentStateTracker* m_persistentStateTracker = nullptr;
    GraphicsArena* m_persistentStateArena = nullptr;
    mutable Futex m_lifecycleMutex;
    mutable Atomic<u32> m_deviceLifecycleState{ 0u };
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

