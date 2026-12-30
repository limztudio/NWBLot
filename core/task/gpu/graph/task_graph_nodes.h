// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "task_graph_declaration_view.h"

#include <core/task/gpu/compiler/compiled_graph.h>
#include <core/task/gpu/task_contract.h>
#include <core/task/gpu/task_desc.h>

#include <global/arena_object.h>
#include <global/atomic.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace GpuTaskGraphDetail{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<typename PayloadT>
class ProvisionalPayloadOwner final : NoCopy{
    static_assert(IsNothrowDestructible_V<PayloadT>);


public:
    ProvisionalPayloadOwner(GraphicsArena& arena, PayloadT* const payload)noexcept
        : m_arena(arena)
        , m_payload(payload)
    {}
    ~ProvisionalPayloadOwner()noexcept{
        DestroyArenaObjectNoexcept(m_arena, m_payload);
    }


public:
    [[nodiscard]] PayloadT& operator*()const noexcept{ return *m_payload; }

    [[nodiscard]] PayloadT* operator->()const noexcept{ return m_payload; }


public:
    [[nodiscard]] PayloadT* get()const noexcept{ return m_payload; }

    [[nodiscard]] PayloadT* release()noexcept{
        PayloadT* const payload = m_payload;
        m_payload = nullptr;
        return payload;
    }

    void publish()noexcept{ m_payload = nullptr; }


private:
    GraphicsArena& m_arena;
    PayloadT* m_payload = nullptr;
};

struct TaskLifecycleState{
    enum Enum : u8{
        Declared,
        Recording,
        Recorded,
        Submitting,
        Accepting,
        Accepted,
        Discarded,
    };
};

struct SubmissionBindingState{
    enum Enum : u8{
        None,
        Active,
        ExceptionClosing,
        Resolved,
    };
};

struct GpuTaskNode{
    static constexpr u16 s_LifecycleStateMask = 0x00ffu;
    static constexpr u16 s_RecordThunkInProgressBit = 0x0100u;
    static constexpr u16 s_RecordThunkCompletedBit = 0x0200u;

    static_assert(AtomicRef<u16>::is_always_lock_free, "GpuTaskNode lifecycle word must be lock-free");

    Name identity = s_NameNone;
    GpuTaskCommandRequirements commands;
    GpuTaskSchedulingHint scheduling;
    u32 markerLabelOffset = 0u;
    u32 markerLabelSize = 0u;
    u32 dependencyOffset = 0u;
    u32 dependencyCount = 0u;
    u32 externalDependencyOffset = 0u;
    u32 externalDependencyCount = 0u;
    u32 resourceUseOffset = 0u;
    u32 resourceUseCount = 0u;
    u32 resourceVersionUseOffset = 0u;
    u32 resourceVersionUseCount = 0u;
    u32 directResourceUseCount = 0u;
    u32 declaredResourceSetUseCount = 0u;
    u32 expandedResourceSetMemberUseCount = 0u;
    void* payload = nullptr;
    usize payloadObjectSize = 0u;
    GpuTaskRecordThunk recordPayload = nullptr;
    GpuTaskAcceptedThunk acceptPayload = nullptr;
    GpuTaskDiscardedThunk discardPayload = nullptr;
    GpuTaskPayloadDestroyThunk destroyPayload = nullptr;
    mutable u64 lifecycleAttemptGeneration = 0u;
    mutable u64 recordingClaimGeneration = 0u;
    mutable u64 submissionClaimGeneration = 0u;
    mutable u64 discardNotificationGeneration = 0u;
    GpuTaskTimingMetadata timing;
    alignas(alignof(u16)) mutable u16 lifecycleWord = 0u;

    [[nodiscard]] static constexpr u16 MakeLifecycleWord(
        const TaskLifecycleState::Enum state,
        const b8 inProgress = false,
        const b8 completed = false
    )noexcept{
        return static_cast<u16>(
            static_cast<u16>(state)
            | (inProgress ? s_RecordThunkInProgressBit : 0u)
            | (completed ? s_RecordThunkCompletedBit : 0u)
        );
    }

    [[nodiscard]] static constexpr TaskLifecycleState::Enum DecodeLifecycleState(const u16 word)noexcept{
        return static_cast<TaskLifecycleState::Enum>(word & s_LifecycleStateMask);
    }

    [[nodiscard]] static constexpr b8 DecodeRecordThunkInProgress(const u16 word)noexcept{
        return (word & s_RecordThunkInProgressBit) != 0u;
    }

    [[nodiscard]] static constexpr b8 DecodeRecordThunkCompleted(const u16 word)noexcept{
        return (word & s_RecordThunkCompletedBit) != 0u;
    }

    [[nodiscard]] u16 loadLifecycleWord(const MemoryOrder order = MemoryOrder::acquire)const noexcept{
        return AtomicRef<u16>(lifecycleWord).load(order);
    }

    [[nodiscard]] TaskLifecycleState::Enum lifecycleState(const MemoryOrder order = MemoryOrder::acquire)const noexcept{
        return DecodeLifecycleState(loadLifecycleWord(order));
    }

    void setLifecycle(const TaskLifecycleState::Enum state, const b8 inProgress = false, const b8 completed = false)const noexcept{
        AtomicRef<u16>(lifecycleWord).store(MakeLifecycleWord(state, inProgress, completed), MemoryOrder::release);
    }

    [[nodiscard]] b8 compareExchangeLifecycleWord(
        u16& expected,
        const u16 desired,
        const MemoryOrder successOrder = MemoryOrder::acq_rel,
        const MemoryOrder failureOrder = MemoryOrder::acquire
    )const noexcept{
        return AtomicRef<u16>(lifecycleWord).compare_exchange_strong(expected, desired, successOrder, failureOrder);
    }
};

struct GpuGraphResourceNode{
    Name identity = s_NameNone;
    TextureHandle texture;
    BufferHandle buffer;
    RayTracingAccelStructHandle accelStruct;
    GpuExternalCompletionId initialAvailabilityCompletion;
    u32 markerLabelOffset = 0u;
    u32 markerLabelSize = 0u;
    u32 initialOwnerHandoffSourceOffset = 0u;
    u32 initialOwnerHandoffSourceCount = 0u;
    u32 queueFamilyIndexOffset = 0u;
    u32 queueFamilyIndexCount = 0u;
    ResourceStates::Mask initialState = ResourceStates::Unknown;
    ResourceStates::Mask externalFinalState = ResourceStates::Unknown;
    GpuPhysicalQueueId directConsumerQueue;
    GpuGraphResourceType::Enum type = GpuGraphResourceType::HazardDomain;
    ResourceQueueSharing::Mask queueSharing = ResourceQueueSharing::Exclusive;
    u16 deviceGeneration = 0u;
    b8 usesConcurrentSharing = false;
    b8 hasQueueAdmission = false;
    GpuPhysicalQueueId externalFinalReleaseDestinationQueue;
    GpuPhysicalQueueId initialOwnerQueue;
};

template<typename KeyT>
struct TypedPointerHasher{
    [[nodiscard]] usize operator()(const KeyT& key)const noexcept{
        usize hash = Hasher<const void*>{}(key.pointer);
        HashCombine(hash, static_cast<u8>(key.type));
        return hash;
    }
};

template<typename KeyT>
struct TypedPointerEqual{
    [[nodiscard]] b8 operator()(const KeyT& left, const KeyT& right)const noexcept{
        return left.pointer == right.pointer && left.type == right.type;
    }
};

struct ResourcePointerKey{
    const void* pointer = nullptr;
    GpuGraphResourceType::Enum type = GpuGraphResourceType::HazardDomain;

    template<typename T>
    [[nodiscard]] static ResourcePointerKey FromObject(const T& value, const GpuGraphResourceType::Enum type)noexcept{ return { &value, type }; }
    template<typename T>
    static ResourcePointerKey FromObject(const T&&, GpuGraphResourceType::Enum) = delete;
};

using ResourcePointerEqual = TypedPointerEqual<ResourcePointerKey>;

struct ResourceImportMatch{
    u32 index = Limit<u32>::s_Max;
    b8 samePointer = false;
};

struct ResourceBinding{
    const TextureHandle* texture = nullptr;
    const BufferHandle* buffer = nullptr;
    const RayTracingAccelStructHandle* accelStruct = nullptr;
    u16 deviceGeneration = 0u;
};

struct GpuGraphResourceVersionNode{
    GpuGraphResourceId resource;
    GpuTaskResourceRange range;
    GpuGraphResourceVersionOrigin::Enum origin = GpuGraphResourceVersionOrigin::kCount;
};

struct GpuGraphResourceSetNode{
    Name identity = s_NameNone;
    u32 markerLabelOffset = 0u;
    u32 markerLabelSize = 0u;
    u32 memberOffset = 0u;
    u32 memberCount = 0u;
};

struct GpuGraphPipelineNode{
    Name identity = s_NameNone;
    u32 markerLabelOffset = 0u;
    u32 markerLabelSize = 0u;
    u16 deviceGeneration = 0u;
    GpuGraphPipelineType::Enum type = GpuGraphPipelineType::kCount;
    GraphicsPipelineHandle graphicsPipeline;
    ComputePipelineHandle computePipeline;
    MeshletPipelineHandle meshletPipeline;
    RayTracingPipelineHandle rayTracingPipeline;
};

struct PipelinePointerKey{
    const void* pointer = nullptr;
    GpuGraphPipelineType::Enum type = GpuGraphPipelineType::kCount;
};

using PipelinePointerEqual = TypedPointerEqual<PipelinePointerKey>;

struct PipelineImportMatch{
    u32 index = Limit<u32>::s_Max;
    b8 samePointer = false;
};

struct PipelineBinding{
    const GraphicsPipelineHandle* graphicsPipeline = nullptr;
    const ComputePipelineHandle* computePipeline = nullptr;
    const MeshletPipelineHandle* meshletPipeline = nullptr;
    const RayTracingPipelineHandle* rayTracingPipeline = nullptr;
    u16 deviceGeneration = 0u;
};

struct GpuExternalCompletionNode{
    Name identity = s_NameNone;
    u32 markerLabelOffset = 0u;
    u32 markerLabelSize = 0u;
    QueueSubmissionToken token;
    GpuHostSignalToken hostSignal;
    CpuTaskHandle cpuTask;
    GpuExternalCompletionKind::Enum kind = GpuExternalCompletionKind::None;
    GpuCpuDependencyStage::Enum cpuDependencyStage = GpuCpuDependencyStage::Execute;
};

struct alignas(16) GpuUploadBlobStorageBlock{
    u8 bytes[16];
};

struct GpuUploadBlobNode{
    usize dataOffset = 0u;
    usize dataSize = 0u;
    u32 overflowIndex = Limit<u32>::s_Max;
    u32 stagingSliceIndex = Limit<u32>::s_Max;
};

struct MarkerLabelRange{
    u32 offset = 0u;
    u32 size = 0u;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

