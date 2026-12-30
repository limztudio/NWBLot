// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <core/task/gpu/compiler/compiled_graph.h>
#include <core/task/gpu/graph/task_graph.h>

#include <core/alloc/scratch.h>
#include <core/graphics/rhi/device.h>

#include <global/sync.h>
#include <global/simd/vector.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class GpuTimingRecorder;
class GpuTimingSubmissionTicket;
class GpuTaskScheduler;
class GpuNativePacketRecorder;
class GpuPersistentStateTracker;
class GpuGraphSubmissionTransaction;
struct GpuTaskGraphRuntimeStatistics;


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace GpuPacketRuntimeDetail{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


inline constexpr Name s_PacketStateFanInScratchArena("core/task/gpu/packet_state_fan_in");


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct GpuRecordedPacket{
    static constexpr usize s_MaxCommandLists = 12u;

    GpuSubmissionPacketId packet;
    Array<CommandListHandle, s_MaxCommandLists> ownedCommandLists{};
    Array<CommandList*, s_MaxCommandLists> commandLists{};
    Array<u64, s_MaxCommandLists> commandListRecordingLeaseSerials{};
    u32 taskCount = 0u;
    u32 barrierCount = 0u;
    f64 commandListAcquisitionSeconds = 0.0;
    f64 graphBarrierRecordingSeconds = 0.0;
    f64 taskRecordSeconds = 0.0;
    u64 recordingBeginNanoseconds = 0u;
    u64 recordingEndNanoseconds = 0u;
    f64 recordingSeconds = 0.0;
    u64 recordingWorkerDomain = 0u;
    u32 recordingWorkerIndex = 0u;
    u8 commandListCount = 0u;
};

struct GpuTaskGraphRecordingStatistics{
    u64 graphGeneration = 0u;
    u64 planGeneration = 0u;
    u64 recordingAttemptGeneration = 0u;
    u16 deviceGeneration = 0u;
    usize packetCount = 0u;
    usize taskCount = 0u;
    usize commandListCount = 0u;
    usize barrierCount = 0u;
    usize workerRoutedPacketCount = 0u;
    usize parallelPacketCount = 0u;
    f64 commandListAcquisitionSeconds = 0.0;
    f64 graphBarrierRecordingSeconds = 0.0;
    f64 taskRecordSeconds = 0.0;
    f64 recordingSeconds = 0.0;
    f64 recordingElapsedSeconds = 0.0;
    f64 readyFrontierElapsedSeconds = 0.0;
    f64 readyFrontierWorkerBusySeconds = 0.0;
    f64 readyFrontierWorkerCapacitySeconds = 0.0;


public:
    [[nodiscard]] f64 readyFrontierWorkerUtilization()const noexcept;
    [[nodiscard]] b8 valid()const noexcept{ return graphGeneration != 0u && planGeneration != 0u; }
};

struct GpuTaskGraphPhysicalQueueRecordingStatistics{
    u64 graphGeneration = 0u;
    u64 planGeneration = 0u;
    u64 recordingAttemptGeneration = 0u;
    GpuPhysicalQueueId queue;
    u16 deviceGeneration = 0u;
    CommandQueue::Enum queueClass = CommandQueue::kCount;
    usize packetCount = 0u;
    usize taskCount = 0u;
    usize commandListCount = 0u;
    usize barrierCount = 0u;
    usize workerRoutedPacketCount = 0u;
    usize parallelPacketCount = 0u;
    f64 commandListAcquisitionSeconds = 0.0;
    f64 graphBarrierRecordingSeconds = 0.0;
    f64 taskRecordSeconds = 0.0;
    f64 recordingSeconds = 0.0;


public:
    [[nodiscard]] b8 valid()const noexcept{
        return graphGeneration != 0u && planGeneration != 0u && deviceGeneration != 0u && queue.valid() && queue.deviceGeneration == deviceGeneration && queueClass < CommandQueue::kCount;
    }
};


class GpuRecordedGraph final : NoCopy{
    friend GpuTaskGraphRuntimeStatistics CollectGpuTaskGraphRuntimeStatistics(const GpuCompiledGraph& compiledGraph, const GpuCompiledGraph::ReadView& planAccess, const GpuRecordedGraph& recordedGraph, const GpuGraphSubmissionTransaction& transaction)noexcept;
    friend class GpuGraphSubmissionTransaction;
    friend class GpuNativePacketRecorder;
    friend class GpuTaskScheduler;


private:
    struct ArtifactStorage;
    struct ArtifactOperationMode{
        enum Enum : u8{
            Read,
            WaitRead,
            Exclusive,
        };
    };
    class ArtifactOperation final : NoCopy{
    private:
        static thread_local ArtifactOperation* s_ActiveOperation;


    public:
        [[nodiscard]] static b8 Active()noexcept{ return s_ActiveOperation != nullptr; }
        [[nodiscard]] static b8 ActiveFor(const GpuRecordedGraph& recordedGraph)noexcept;
        [[nodiscard]] static b8 ActiveExclusiveFor(const GpuRecordedGraph& recordedGraph)noexcept;
        [[nodiscard]] static b8 ActiveScopeIs(const ArtifactOperation& operation)noexcept;


    public:
        ArtifactOperation(const GpuRecordedGraph& recordedGraph, ArtifactOperationMode::Enum mode)noexcept;
        ~ArtifactOperation()noexcept;


    public:
        [[nodiscard]] b8 valid()const noexcept{ return m_recordedGraph != nullptr; }
        [[nodiscard]] b8 validFor(const GpuRecordedGraph& recordedGraph)const noexcept{
            return m_recordedGraph == &recordedGraph;
        }
        [[nodiscard]] b8 exclusiveFor(const GpuRecordedGraph& recordedGraph)const noexcept{
            return m_recordedGraph == &recordedGraph && m_exclusive;
        }


    private:
        const GpuRecordedGraph* m_recordedGraph = nullptr;
        ArtifactOperation* m_previousOperation = nullptr;
        b8 m_exclusive = false;
        b8 m_ownsAdmission = false;
    };
    struct PacketRecordingScratch final : NoCopy{
        static constexpr usize s_CommandListBucketCount = 16u;
        static constexpr u32 s_InvalidCommandListIndex = Limit<u32>::s_Max;

        struct CachedCommandList{
            CommandListParameters parameters;
            CommandListHandle commandList;
            u32 nextInBucket = s_InvalidCommandListIndex;
        };
        struct PreflightCachedResource{
            u64 stamp = 0u;
            Texture* texture = nullptr;
            Buffer* buffer = nullptr;
            RayTracingAccelStruct* accelStruct = nullptr;
            ResourceStates::Mask permanentState = ResourceStates::Unknown;
            ResourceStates::Mask lastValidatedState = ResourceStates::Unknown;
            ResourceQueueSharing::Mask queueSharing = ResourceQueueSharing::Exclusive;
            GpuGraphResourceType::Enum type = GpuGraphResourceType::HazardDomain;
            b8 hasBackendResource = false;
            b8 baseValidated = false;
            b8 hasLastValidatedState = false;
            b8 resolved = false;
        };

        GlobalUniquePtr<Alloc::ScratchArena> stateFanInScratchArena;
        CommandListResourceStateHandoff initialStateSeed;
        CommandListResourceStateHandoff stateSubsetScratch;
        CommandListResourceStateHandoff stateMergeScratch;
        CommandListResourceStateHandoff externalBaseStateSeed;
        CommandListResourceStateHandoff externalMergedStateSeed;
        GraphicsVector<CachedCommandList> commandLists;
        GraphicsVector<CommandListResourceStateHandoff> seedSubsetBatch;
        GraphicsVector<PreflightCachedResource> preflightResourceCache;
        Array<u32, s_CommandListBucketCount> commandListBucketHeads{};
        Array<u32, s_CommandListBucketCount> commandListBucketCursors{};
        u64 preflightCacheStamp = 0u;
        u16 commandListCacheDeviceGeneration = 0u;


    public:
        [[nodiscard]] static usize CommandListBucketIndex(const CommandListParameters& parameters)noexcept;


    public:
        explicit PacketRecordingScratch(GraphicsArena& arena)noexcept
            : initialStateSeed(arena)
            , stateSubsetScratch(arena)
            , stateMergeScratch(arena)
            , externalBaseStateSeed(arena)
            , externalMergedStateSeed(arena)
            , commandLists(arena)
            , seedSubsetBatch(arena)
            , preflightResourceCache(arena)
        {
            commandListBucketHeads.fill(s_InvalidCommandListIndex);
            commandListBucketCursors.fill(s_InvalidCommandListIndex);
        }

        [[nodiscard]] b8 ensureValid(GraphicsArena& arena);
        [[nodiscard]] Expected<CommandListHandle> acquireCommandList(Device& device, const CommandListParameters& parameters);
        void clearCommandListCache()noexcept;
        void reset()noexcept;
        [[nodiscard]] b8 valid()const noexcept{ return stateFanInScratchArena != nullptr; }
    };


private:
    static constexpr u32 s_ArtifactOperationWriterBit = 1u << 31u;
    static constexpr u32 s_ArtifactOperationReaderMask = s_ArtifactOperationWriterBit - 1u;


private:
    static void RetireStorageWithoutCallbacks(ArtifactStorage& storage)noexcept;


public:
    explicit GpuRecordedGraph(GraphicsArena& arena)noexcept;
    ~GpuRecordedGraph()noexcept;


public:
    [[nodiscard]] b8 tryReset(const GpuCompiledGraph& compiledGraph);
    void reset(const GpuCompiledGraph& compiledGraph);
    [[nodiscard]] b8 releaseCommandListCache()noexcept;
    [[nodiscard]] b8 validFor(const GpuCompiledGraph& compiledGraph, const GpuCompiledGraph::ReadView& planAccess)const noexcept;
    [[nodiscard]] b8 validFor(const GpuTaskGraph& graph, const GpuTaskGraph::DeclarationReadView& declarationAccess, const GpuCompiledGraph& compiledGraph, const GpuCompiledGraph::ReadView& planAccess)const noexcept;
    [[nodiscard]] u64 recordingAttemptGeneration()const noexcept;
    [[nodiscard]] GpuTaskGraphRecordingStatistics recordingStatistics(const GpuCompiledGraph& compiledGraph, const GpuCompiledGraph::ReadView& planAccess)const noexcept;
    [[nodiscard]] GpuTaskGraphPhysicalQueueRecordingStatistics physicalQueueRecordingStatistics(const GpuCompiledGraph& compiledGraph, const GpuCompiledGraph::ReadView& planAccess, const GpuPhysicalQueueId& queue)const noexcept;
    [[nodiscard]] Optional<GpuRecordedPacket> packetSnapshot(const GpuSubmissionPacketId& packet)const noexcept;


private:
    void revokeCommandListPublicationsWithoutCallbacks(ArtifactStorage& storage)noexcept;
    [[nodiscard]] b8 prepareStorageCandidateLayout(const GpuCompiledGraph& compiledGraph, const GpuCompiledGraph::ReadView& planAccess);
    [[nodiscard]] b8 prepareResetStorageCandidate(const GpuCompiledGraph& compiledGraph, const GpuCompiledGraph::ReadView& planAccess);
    [[nodiscard]] b8 prepareRecordingStorageCandidate(const GpuCompiledGraph& compiledGraph, const GpuCompiledGraph::ReadView& planAccess, GpuTimingRecorder* timingRecorder);
    void publishStorageCandidate(const GpuTaskGraph* graphIdentity, const GpuCompiledGraph& compiledGraph, const GpuCompiledGraph::ReadView& planAccess, u64 recordingAttemptGeneration, const ArtifactOperation& artifactAccess)noexcept;
    [[nodiscard]] b8 validForWithinArtifactOperation(const GpuCompiledGraph& compiledGraph, const GpuCompiledGraph::ReadView& planAccess, const ArtifactOperation& artifactAccess)const noexcept;
    [[nodiscard]] b8 validForWithinArtifactOperation(
        const GpuTaskGraph& graph,
        const GpuTaskGraph::DeclarationReadView& declarationAccess,
        const GpuCompiledGraph& compiledGraph,
        const GpuCompiledGraph::ReadView& planAccess,
        const ArtifactOperation& artifactAccess
    )const noexcept;
    void discardPacketTimingTicket(const GpuSubmissionPacketId& packet, const ArtifactOperation& artifactAccess);
    void abandonPacketTimingTicketWithoutCallbacks(const GpuSubmissionPacketId& packet, const ArtifactOperation& artifactAccess)noexcept;
    [[nodiscard]] GpuTimingSubmissionTicket* packetTimingTicket(const GpuSubmissionPacketId& packet, const ArtifactOperation& artifactAccess)const noexcept;
    [[nodiscard]] Expected<const CommandListResourceStateHandoff*> buildPacketInitialStateSeed(
        PacketRecordingScratch& scratch,
        Alloc::ScratchArena& stateFanInScratchArena,
        const Device& device,
        const GpuPersistentStateTracker* persistentStateTracker,
        const GpuTaskGraph& graph,
        const GpuTaskGraph::DeclarationReadView& declarationAccess,
        const GpuCompiledGraph& compiledGraph,
        const GpuCompiledGraph::ReadView& planAccess,
        const ArtifactOperation& artifactAccess,
        const GpuSubmissionPacketId& packetID
    );
    [[nodiscard]] CommandListResourceStateHandoff* packetStateSeed(const GpuSubmissionPacketId& packet, const ArtifactOperation& artifactAccess)noexcept;
    [[nodiscard]] const CommandListResourceStateHandoff* packetStateSeed(const GpuSubmissionPacketId& packet, const ArtifactOperation& artifactAccess)const noexcept;
    [[nodiscard]] b8 ensureWorkerRecordingScratch(usize slotCount, const ArtifactOperation& artifactAccess);
    [[nodiscard]] PacketRecordingScratch* workerRecordingScratch(usize slotIndex, const ArtifactOperation& artifactAccess)noexcept;
    [[nodiscard]] PacketRecordingScratch* serialRecordingScratch(const ArtifactOperation& artifactAccess)noexcept;
    [[nodiscard]] GpuRecordedPacket* packetStorage(const GpuSubmissionPacketId& packet, const ArtifactOperation& artifactAccess)noexcept;
    void clearPacketPublicationWithoutCallbacks(const GpuSubmissionPacketId& packet, const ArtifactOperation& artifactAccess)noexcept;
    [[nodiscard]] const GpuRecordedPacket* findWithinArtifactOperation(const GpuSubmissionPacketId& packet, const ArtifactOperation& artifactAccess)const noexcept;
    [[nodiscard]] GpuTimingRecorder* timingRecorderWithinArtifactOperation(const ArtifactOperation& artifactAccess)const noexcept;
    [[nodiscard]] u64 recordingAttemptGenerationWithinArtifactOperation(const ArtifactOperation& artifactAccess)const noexcept;
    void addRecordingElapsedSeconds(f64 elapsedSeconds, const ArtifactOperation& artifactAccess)noexcept;
    void addReadyFrontierStatistics(f64 elapsedSeconds, f64 workerBusySeconds, f64 workerCapacitySeconds, const ArtifactOperation& artifactAccess)noexcept;
    void cachePacketRecordingOverlaps(const GpuCompiledGraph& compiledGraph, const GpuCompiledGraph::ReadView& planAccess, Span<const u32> packetIndices, const ArtifactOperation& artifactAccess, Alloc::ScratchArena& scratchArena);


private:
    GraphicsArena& m_arena;
    GlobalUniquePtr<ArtifactStorage> m_activeStorage;
    GlobalUniquePtr<ArtifactStorage> m_candidateStorage;
    PacketRecordingScratch m_serialRecordingScratch;
    GraphicsVector<PacketRecordingScratch> m_workerRecordingScratch;
    GraphicsVector<GlobalUniquePtr<GpuTimingSubmissionTicket>> m_reusableTimingTickets;
    mutable Atomic<u32> m_operationState{ 0u };
    mutable Atomic<u32> m_operationWaiters{ 0u };
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

