// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "ring_queue.h"
#include "native_queue_state.h"
#include "submitted_command_buffer_owner_lookup.h"

#include <core/graphics/vulkan/module.h>
#include <core/graphics/vulkan/backend_forward.h>
#include <core/graphics/vulkan/commands/backend_command_tracking.h>
#include <core/graphics/vulkan/memory/heap_binding_contract.h>
#include <core/graphics/vulkan/upload/host_readback_sync.h>
#include <core/graphics/vulkan/memory/native_resource_provenance.h>
#include <core/task/cpu/scheduler.h>

#include <global/allocation_size.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class Queue final : NoCopy{
    friend class CommandList;
    friend class Device;
    friend class DeviceCrashDiagnostics;
    friend class TrackedCommandBuffer;
    friend class TimerQueryClaimJournal;


private:
    class SubmissionValidator;
    class DescriptorSubmission;
    class CommandArenaStatistics;


private:
    using InFlightCommandBufferQueue = RingQueue<TrackedCommandBufferPtr, 16u>;
    using CommandBufferPoolList = Vector<TrackedCommandBufferPtr, Alloc::GlobalArena>;


private:
    struct DescriptorHeapUseCommitTicket{
        NotNull<GpuDescriptorHeap*> heap;
        NotNull<TrackedCommandBuffer*> commandBuffer;
        QueueSubmissionToken submissionToken;
        usize heapUseIndex = Limit<usize>::s_Max;
    };


public:
    using SubmissionWait = QueueSubmissionWait;


public:
    struct SubmissionSignal{
        VkSemaphore semaphore = VK_NULL_HANDLE;
        u64 value = 0u;
    };
    struct SubmissionCommandListIdentity{
        TrackedCommandBuffer* owner = nullptr;
        u64 recordingLeaseSerial = 0u;
        u64 nativeRecordingID = 0u;
        u64 recordingWorkerDomain = 0u;
        u64 graphRecordingOwnershipSerial = 0u;
        u32 recordingWorkerIndex = 0u;
        b8 graphSubmissionAuthorized = false;
    };
    struct SubmissionReceipt{
        u64 submittedID = 0u;
        usize timelineWaitCount = 0u;
        b8 accepted = false;
    };
    struct SubmissionFailure{
        u64 lastSubmittedID = 0u;
        VkResult nativeResult = VK_SUCCESS;
    };
    struct BatchSubmitEntry{
        CommandList* const* ppCmd = nullptr;
        usize numCmd = 0u;
        const SubmissionCommandListIdentity* expectedCommandLists = nullptr;
        const SubmissionWait* localWaits = nullptr;
        usize localWaitCount = 0u;
        const SubmissionSignal* localSignals = nullptr;
        usize localSignalCount = 0u;
        u64 maxSameQueueWaitValue = 0u;
        b8 forceNativeSubmission = false;
        b8 allowSignalCoalescing = false;
    };
    struct BatchSubmissionResult{
        enum Status : u8{
            Accepted,
            ValidationFailed,
            NativeSubmitFailed,
        };
        Status status = Status::ValidationFailed;
        u64 lastSubmittedID = 0u;
        VkResult nativeResult = VK_SUCCESS;
    };
    struct BatchPreparedEntry{
        usize waitOffset = 0u;
        usize waitCount = 0u;
        usize cmdOffset = 0u;
        usize cmdCount = 0u;
        usize signalOffset = 0u;
        usize signalCount = 0u;
        usize timelineWaitCount = 0u;
        u64 submissionID = 0u;
        b8 hasTimerQueries = false;
    };


private:
    struct WorkerCommandArena{
        u64 recordingWorkerDomain = 0u;
        VkCommandPool commandPool = VK_NULL_HANDLE;
        u32 recordingWorkerIndex = 0u;
        Futex mutex;
        Atomic<WorkerCommandArena*> next = nullptr;
        Atomic<u64> currentCommandBufferCount = 0u;
        Atomic<u64> highWaterCommandBufferCount = 0u;
        Atomic<u64> reusableCommandBufferCount = 0u;
        Atomic<u64> leasedCommandBufferCount = 0u;
        Atomic<u64> pendingCommandBufferCount = 0u;
        Atomic<u64> growthEventCount = 0u;
        Atomic<u64> resetEventCount = 0u;
        CommandBufferPoolList commandBuffersPool;


    public:
        WorkerCommandArena(Alloc::GlobalArena& arena, const u64 workerDomain, const u32 workerIndex)noexcept
            : recordingWorkerDomain(workerDomain)
            , recordingWorkerIndex(workerIndex)
            , commandBuffersPool(arena)
        {}
    };


private:


public:
    Queue(const VulkanContext& context, const GpuPhysicalQueueInfo& info, Device& device, NativeQueueState& nativeQueue);
    ~Queue()noexcept;


public:
    [[nodiscard]] Expected<TrackedCommandBufferPtr, VkResult> getOrCreateCommandBuffer(u64 recordingWorkerDomain = 0u, u32 recordingWorkerIndex = 0u);
    [[nodiscard]] GpuCommandArenaStatistics commandArenaStatistics()const noexcept;
    [[nodiscard]] GpuCommandArenaWorkerStatistics commandArenaWorkerStatistics(u64 recordingWorkerDomain, u32 recordingWorkerIndex)const noexcept;
    [[nodiscard]] Expected<SubmissionReceipt, SubmissionFailure> submit(
        CommandList* const* ppCmd,
        usize numCmd,
        const SubmissionCommandListIdentity* expectedCommandLists = nullptr,
        const SubmissionWait* localWaits = nullptr,
        usize localWaitCount = 0u,
        const SubmissionSignal* localSignals = nullptr,
        usize localSignalCount = 0u,
        b8 forceNativeSubmission = false,
        u64 maxSameQueueWaitValue = 0u
    );
    [[nodiscard]] BatchSubmissionResult submitBatch(Span<SubmissionReceipt> outReceipts, Span<const BatchSubmitEntry> entries, b8 callerPreValidated = false);
    [[nodiscard]] Expected<QueueSubmissionToken> stageAcquiredImageSemaphore(VkSemaphore semaphore);
    [[nodiscard]] Optional<QueueSubmissionToken> tryResolveDeferredAcquireSemaphore(VkSemaphore semaphore)noexcept;
    [[nodiscard]] Expected<QueueSubmissionToken> flushDeferredAcquireSemaphore(VkSemaphore semaphore);
    [[nodiscard]] VkResult updateLastFinishedID(u64 minimumCompletedValue = 0u);
    void waitForIdle();
    [[nodiscard]] u64 lastObservedFinishedID()const noexcept{ return m_lastObservedFinishedID.load(MemoryOrder::acquire); }
    void takeAcceptedSubmissionCallbacksLocked(Vector<CommandListSubmissionCallback, Alloc::ScratchArena>& outCallbacks, Vector<QueueSubmissionToken, Alloc::ScratchArena>& outTokens){
        if(m_executeAcceptedCallbacks.empty())
            return;
        outCallbacks.assign(m_executeAcceptedCallbacks.begin(), m_executeAcceptedCallbacks.end());
        outTokens.assign(m_executeAcceptedCallbackTokens.begin(), m_executeAcceptedCallbackTokens.end());
        m_executeAcceptedCallbacks.clear();
        m_executeAcceptedCallbackTokens.clear();
    }


private:
    void registerCommandBuffer(TrackedCommandBuffer& commandBuffer)noexcept;
    void transitionCommandBufferState(TrackedCommandBuffer& commandBuffer, TrackedCommandBufferArenaState::Enum nextState);
    void commitCommandBufferStateTransition(TrackedCommandBuffer& commandBuffer, TrackedCommandBufferArenaState::Enum nextState)noexcept;
    void unregisterCommandBuffer(TrackedCommandBuffer& commandBuffer)noexcept;
    void collectCompletedCommandBuffers();
    [[nodiscard]] Expected<TrackedCommandBufferPtr, VkResult> createCommandBuffer(VkCommandPool commandPool, Futex* sharedCommandPoolMutex, u64 recordingWorkerDomain, u32 recordingWorkerIndex);
    [[nodiscard]] WorkerCommandArena* findWorkerCommandArena(u64 recordingWorkerDomain, u32 recordingWorkerIndex)const noexcept;
    [[nodiscard]] Expected<NotNull<WorkerCommandArena*>, VkResult> getOrCreateWorkerCommandArena(u64 recordingWorkerDomain, u32 recordingWorkerIndex);
    [[nodiscard]] Expected<TrackedCommandBufferPtr, VkResult> getOrCreateDirectCommandBuffer();
    [[nodiscard]] Expected<TrackedCommandBufferPtr, VkResult> getOrCreateWorkerCommandBuffer(u64 recordingWorkerDomain, u32 recordingWorkerIndex);
    void destroyWorkerCommandArenas()noexcept;
    void recycleCommandBuffer(TrackedCommandBufferPtr cmdBuf);
    [[nodiscard]] b8 coversTimerQueryPrerequisite(const QueueSubmissionToken& prerequisite, b8 prerequisiteObservedComplete, Span<const SubmissionWait> localWaits)const noexcept;


private:
    VkSemaphore m_trackingSemaphore = VK_NULL_HANDLE;
    VkSemaphore m_pendingAcquireWaitSemaphore = VK_NULL_HANDLE;
    VkSemaphore m_lastConsumedAcquireSemaphore = VK_NULL_HANDLE;
    u64 m_lastConsumedAcquireSubmissionID = 0u;
    const VulkanContext& m_context;
    Device& m_device;
    NativeQueueState& m_nativeQueue;
    GpuPhysicalQueueId m_physicalQueue;
    u32 m_queueFamilyIndex;
    CommandQueue::Enum m_queueID;
    Futex m_submissionWorkspaceMutex;
    Futex m_mutex;
    Futex m_workerCommandArenasMutex;
    Vector<SubmissionWait, Alloc::GlobalArena> m_acceptedTimelineWaits;
    Vector<SubmissionWait, Alloc::GlobalArena> m_submitBatchAcceptedTimelineWaits;
    Vector<DescriptorHeapUseCommitTicket, Alloc::GlobalArena> m_submitDescriptorHeapUseCommitTickets;
    Vector<u32, Alloc::GlobalArena> m_submitDescriptorHeapUseStamps;
    Vector<NotNull<TrackedCommandBuffer*>, Alloc::GlobalArena> m_submitValidatedTimerQueryCommandBuffers;
    u32 m_submitDescriptorHeapUseStamp = 0u;
    u64 m_nextExecuteBatchStamp = 1u;
    u64 m_nextSubmitBatchStamp = 1u;
    Vector<BatchPreparedEntry, Alloc::GlobalArena> m_submitBatchEntries;
    Vector<VkSubmitInfo2, Alloc::GlobalArena> m_submitBatchInfos;
    Vector<VkSemaphoreSubmitInfo, Alloc::GlobalArena> m_submitWaitInfos;
    Vector<VkSemaphoreSubmitInfo, Alloc::GlobalArena> m_submitSignalInfos;
    Vector<VkCommandBufferSubmitInfo, Alloc::GlobalArena> m_submitCommandBufferInfos;
    Vector<SubmissionWait, Alloc::GlobalArena> m_executeLocalWaits;
    Vector<SubmissionCommandListIdentity, Alloc::GlobalArena> m_executeExpectedCommandLists;
    Vector<BatchSubmitEntry, Alloc::GlobalArena> m_executeQueueEntries;
    Vector<usize, Alloc::GlobalArena> m_executeWaitOffsets;
    Vector<SubmissionReceipt, Alloc::GlobalArena> m_executeQueueReceipts;
    Vector<CommandListSubmissionCallback, Alloc::GlobalArena> m_executeAcceptedCallbacks;
    Vector<QueueSubmissionToken, Alloc::GlobalArena> m_executeAcceptedCallbackTokens;
    u8 m_executeSubmittedUploadMask = 0u;
    Atomic<u64> m_lastRecordingID = 0u;
    Atomic<u64> m_lastObservedFinishedID{ 0u };
    Atomic<u64> m_publishedSubmittedID{ 0u };
    u64 m_lastSubmittedID = 0;
    u64 m_lastFinishedID = 0;
    InFlightCommandBufferQueue m_commandBuffersInFlight;
    CommandBufferPoolList m_commandBuffersPool;
    Vector<NotNull<WorkerCommandArena*>, Alloc::GlobalArena> m_workerCommandArenas;
    Atomic<WorkerCommandArena*> m_workerCommandArenaHead = nullptr;
    Atomic<u64> m_explicitWorkerArenaCount = 0u;
    Atomic<u64> m_directCommandBufferCount = 0u;
    Atomic<u64> m_directHighWaterCommandBufferCount = 0u;
    Atomic<u64> m_directReusableCommandBufferCount = 0u;
    Atomic<u64> m_directLeasedCommandBufferCount = 0u;
    Atomic<u64> m_pendingDirectCommandBufferCount = 0u;
    Atomic<u64> m_directCommandBufferGrowthEventCount = 0u;
    Atomic<u64> m_directCommandBufferResetEventCount = 0u;
    Atomic<u64> m_pendingWorkerEpochCount = 0u;
    Atomic<u64> m_currentCommandBufferCount = 0u;
    Atomic<u64> m_highWaterCommandBufferCount = 0u;
    Atomic<u64> m_reusableCommandBufferCount = 0u;
    Atomic<u64> m_leasedCommandBufferCount = 0u;
    Atomic<u64> m_pendingCommandBufferCount = 0u;
    Atomic<u64> m_commandBufferGrowthEventCount = 0u;
    Atomic<u64> m_commandBufferResetEventCount = 0u;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

