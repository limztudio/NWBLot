// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "types.h"

#include <core/graphics/rhi/device.h>

#include <global/inplace_function.h>
#include <global/span.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class CommandListResourceStateHandoff;
struct GpuTaskRecordContext;

using GpuTaskRecordThunk = b8(*)(const void* payload, const GpuTaskRecordContext& context, CommandList& commandList);
using GpuTaskAcceptedThunk = void(*)(void* payload, const QueueSubmissionToken& token);
using GpuTaskDiscardedThunk = void(*)(void* payload);
using GpuTaskPayloadDestroyThunk = void(*)(GraphicsArena& arena, void* payload)noexcept;

struct GpuTaskCommandRequirements{
    GpuQueueCapability::Mask requiredCapabilities = GpuQueueCapability::None;
    b8 requiresPrimaryGraphicsQueue = false;
    GpuQueueCapability::Mask alternativeCapabilities = GpuQueueCapability::None;
    GpuQueueCapability::Mask additionalAlternativeCapabilities = GpuQueueCapability::None;
    GpuPhysicalQueueId externalQueue = {};


public:
    [[nodiscard]] constexpr GpuQueueCapability::Mask allowedCapabilities()const noexcept{
        return static_cast<GpuQueueCapability::Mask>(static_cast<u8>(requiredCapabilities) | static_cast<u8>(alternativeCapabilities) | static_cast<u8>(additionalAlternativeCapabilities));
    }
};

struct GpuTaskSchedulingHint{
    GpuTaskCostHint::Enum cost = GpuTaskCostHint::Medium;
    b8 overlapPreferred = true;
    b8 avoidQueueCrossing = false;
    b8 forceSubmissionBoundary = false;
    b8 allowPacketMerge = true;
    b8 mergeWithPrevious = false;
    b8 allowMergeAcrossConsumerFrontier = false;
    b8 joinsAcceptedQueueFrontier = false;
    b8 isRecoverySubmission = false;
    b8 allowParallelRecording = false;
    b8 allowSameClassQueueRouting = false;
    b8 preferNonPrimarySameClassQueue = false;
    b8 preserveSameClassQueueWithDirectDependency = false;
    b8 allowCrossFamilySameClassQueueRouting = false;
    b8 allowTimingFeedbackRouting = false;
    b8 allowCrossClassTimingFeedbackRouting = false;
    Name frontierScoredMergeDomain = {};
};

namespace GpuTaskTimingPolicy{
    enum Enum : u8{
        None,
        PacketOnly,
        Task,

        kCount,
    };
};

struct GpuTaskTimingMetadata{
    u32 variant = 0u;
    u32 resolutionClass = 0u;
    GpuTaskTimingPolicy::Enum policy = GpuTaskTimingPolicy::None;
};

[[nodiscard]] inline Expected<Name> GpuTaskPacketTimingScopeName(const Name& firstTaskIdentity){
    return DeriveName(firstTaskIdentity, AStringView(".packet"));
}

struct GpuGraphInitialOwnerHandoffSourceDesc{
    GpuTaskResourceRange range;
    GpuPhysicalQueueId sourceQueue;
    GpuPhysicalQueueId destinationQueue;
    GpuExternalCompletionId completion;
    QueueSubmissionToken minimumCompletionToken;
    const CommandListResourceStateHandoff* stateSource = nullptr;
    void setStateSource(const CommandListResourceStateHandoff& source)noexcept{ stateSource = &source; }
    void setStateSource(const CommandListResourceStateHandoff&&) = delete;
};

struct GpuGraphResourceDesc{
    Name identity = s_NameNone;
    AStringView markerLabel;
    ResourceStates::Mask initialState = ResourceStates::Unknown;
    ResourceStates::Mask externalFinalState = ResourceStates::Unknown;
    GpuPhysicalQueueId externalFinalReleaseDestinationQueue;
    GpuPhysicalQueueId initialOwnerQueue;
    const GpuGraphInitialOwnerHandoffSourceDesc* initialOwnerHandoffSources = nullptr;
    usize initialOwnerHandoffSourceCount = 0u;
    GpuExternalCompletionId initialAvailabilityCompletion;
    GpuPhysicalQueueId directConsumerQueue = {};
    GpuGraphResourceType::Enum type = GpuGraphResourceType::HazardDomain;
    ResourceQueueSharing::Mask queueSharing = ResourceQueueSharing::Exclusive;
    b8 hasExplicitInitialState = false;


public:
    constexpr GpuGraphResourceDesc& setIdentity(const Name& value)noexcept{ identity = value; return *this; }

    constexpr GpuGraphResourceDesc& setMarkerLabel(const AStringView value)noexcept{ markerLabel = value; return *this; }

    constexpr GpuGraphResourceDesc& setType(const GpuGraphResourceType::Enum value)noexcept{ type = value; return *this; }

    constexpr GpuGraphResourceDesc& setInitialState(const ResourceStates::Mask value)noexcept{ initialState = value; hasExplicitInitialState = true; return *this; }

    constexpr GpuGraphResourceDesc& setExternalFinalState(const ResourceStates::Mask value)noexcept{ externalFinalState = value; return *this; }

    constexpr GpuGraphResourceDesc& setExternalFinalReleaseDestinationQueue(const GpuPhysicalQueueId value)noexcept{ externalFinalReleaseDestinationQueue = value; return *this; }

    constexpr GpuGraphResourceDesc& setInitialOwnerQueue(const GpuPhysicalQueueId value)noexcept{ initialOwnerQueue = value; return *this; }

    constexpr GpuGraphResourceDesc& setInitialOwnerHandoffSources(const Span<const GpuGraphInitialOwnerHandoffSourceDesc> values)noexcept{
        initialOwnerHandoffSources = values.data();
        initialOwnerHandoffSourceCount = values.size();
        return *this;
    }

    constexpr GpuGraphResourceDesc& setQueueSharing(const ResourceQueueSharing::Mask value)noexcept{ queueSharing = value; return *this; }

    constexpr GpuGraphResourceDesc& setInitialAvailabilityCompletion(const GpuExternalCompletionId value)noexcept{ initialAvailabilityCompletion = value; return *this; }

    constexpr GpuGraphResourceDesc& setDirectConsumerQueue(const GpuPhysicalQueueId value)noexcept{ directConsumerQueue = value; return *this; }
};

struct GpuGraphResourceVersionDesc{
    GpuGraphResourceId resource;
    GpuTaskResourceRange range;
    GpuGraphResourceVersionOrigin::Enum origin = GpuGraphResourceVersionOrigin::kCount;


public:
    constexpr GpuGraphResourceVersionDesc& setResource(const GpuGraphResourceId value)noexcept{ resource = value; return *this; }

    constexpr GpuGraphResourceVersionDesc& setRange(const GpuTaskResourceRange& value)noexcept{ range = value; return *this; }

    constexpr GpuGraphResourceVersionDesc& setOrigin(const GpuGraphResourceVersionOrigin::Enum value)noexcept{ origin = value; return *this; }
};

struct GpuGraphResourceSetDesc{
    Name identity = s_NameNone;
    AStringView markerLabel;
    const GpuGraphResourceId* members = nullptr;
    usize memberCount = 0u;


public:
    constexpr GpuGraphResourceSetDesc& setIdentity(const Name& value)noexcept{ identity = value; return *this; }

    constexpr GpuGraphResourceSetDesc& setMarkerLabel(const AStringView value)noexcept{ markerLabel = value; return *this; }

    constexpr GpuGraphResourceSetDesc& setMembers(const Span<const GpuGraphResourceId> values)noexcept{
        members = values.data();
        memberCount = values.size();
        return *this;
    }
};

struct GpuGraphPipelineDesc{
    Name identity = s_NameNone;
    AStringView markerLabel;
    GpuGraphPipelineType::Enum type = GpuGraphPipelineType::kCount;


public:
    constexpr GpuGraphPipelineDesc& setIdentity(const Name& value)noexcept{ identity = value; return *this; }

    constexpr GpuGraphPipelineDesc& setMarkerLabel(const AStringView value)noexcept{ markerLabel = value; return *this; }

    constexpr GpuGraphPipelineDesc& setType(const GpuGraphPipelineType::Enum value)noexcept{ type = value; return *this; }
};

struct GpuExternalCompletionDesc{
    Name identity = s_NameNone;
    AStringView markerLabel;
    QueueSubmissionToken token;
    GpuHostSignalToken hostSignal;
    CpuTaskHandle cpuTask;
    GpuCpuDependencyStage::Enum cpuDependencyStage = GpuCpuDependencyStage::Execute;


public:
    constexpr GpuExternalCompletionDesc& setIdentity(const Name& value)noexcept{ identity = value; return *this; }

    constexpr GpuExternalCompletionDesc& setMarkerLabel(const AStringView value)noexcept{ markerLabel = value; return *this; }

    constexpr GpuExternalCompletionDesc& setToken(const QueueSubmissionToken& value)noexcept{ token = value; return *this; }

    constexpr GpuExternalCompletionDesc& setHostSignal(const GpuHostSignalToken& value)noexcept{ hostSignal = value; return *this; }

    constexpr GpuExternalCompletionDesc& setCpuTask(const CpuTaskHandle& value, const GpuCpuDependencyStage::Enum stage = GpuCpuDependencyStage::Execute)noexcept{ cpuTask = value; cpuDependencyStage = stage; return *this; }
};

struct GpuTaskDesc{
    Name identity = s_NameNone;
    AStringView markerLabel;
    GpuTaskSchedulingHint scheduling;
    const GpuTaskId* dependencies = nullptr;
    usize dependencyCount = 0u;
    const GpuExternalCompletionId* externalDependencies = nullptr;
    usize externalDependencyCount = 0u;
    const GpuTaskResourceUse* resourceUses = nullptr;
    usize resourceUseCount = 0u;
    const GpuTaskResourceSetUse* resourceSetUses = nullptr;
    usize resourceSetUseCount = 0u;
    const GpuTaskResourceVersionUse* resourceVersionUses = nullptr;
    usize resourceVersionUseCount = 0u;
    GpuTaskTimingMetadata timing;


public:
    constexpr GpuTaskDesc& setIdentity(const Name& value)noexcept{ identity = value; return *this; }

    constexpr GpuTaskDesc& setMarkerLabel(const AStringView value)noexcept{ markerLabel = value; return *this; }

    constexpr GpuTaskDesc& setScheduling(const GpuTaskSchedulingHint& value)noexcept{ scheduling = value; return *this; }

    constexpr GpuTaskDesc& setDependencies(const Span<const GpuTaskId> values)noexcept{
        dependencies = values.data();
        dependencyCount = values.size();
        return *this;
    }

    [[nodiscard]] constexpr Span<const GpuTaskId> dependenciesSpan()const noexcept{
        return Span<const GpuTaskId>(dependencies, dependencyCount);
    }

    constexpr GpuTaskDesc& setDependency(const GpuTaskId& value)noexcept{ return setDependencies({ &value, 1u }); }
    GpuTaskDesc& setDependency(const GpuTaskId&&) = delete;

    constexpr GpuTaskDesc& setExternalDependencies(const Span<const GpuExternalCompletionId> values)noexcept{
        externalDependencies = values.data();
        externalDependencyCount = values.size();
        return *this;
    }

    [[nodiscard]] constexpr Span<const GpuExternalCompletionId> externalDependenciesSpan()const noexcept{
        return Span<const GpuExternalCompletionId>(externalDependencies, externalDependencyCount);
    }

    constexpr GpuTaskDesc& setResourceUses(const Span<const GpuTaskResourceUse> values)noexcept{
        resourceUses = values.data();
        resourceUseCount = values.size();
        return *this;
    }

    [[nodiscard]] constexpr Span<const GpuTaskResourceUse> resourceUsesSpan()const noexcept{
        return Span<const GpuTaskResourceUse>(resourceUses, resourceUseCount);
    }

    constexpr GpuTaskDesc& setResourceSetUses(const Span<const GpuTaskResourceSetUse> values)noexcept{
        resourceSetUses = values.data();
        resourceSetUseCount = values.size();
        return *this;
    }

    constexpr GpuTaskDesc& setTiming(const GpuTaskTimingMetadata& value)noexcept{ timing = value; return *this; }

    constexpr GpuTaskDesc& setResourceVersionUses(const Span<const GpuTaskResourceVersionUse> values)noexcept{
        resourceVersionUses = values.data();
        resourceVersionUseCount = values.size();
        return *this;
    }
};

struct GpuCopyBufferTaskRegion{
    GpuGraphResourceId source;
    u64 sourceOffsetBytes = 0u;
    GpuGraphResourceId destination;
    u64 destinationOffsetBytes = 0u;
    u64 dataSizeBytes = 0u;
};

struct GpuCopyBufferTaskDesc{
    const GpuCopyBufferTaskRegion* regions = nullptr;
    usize regionCount = 0u;
    QueueSubmissionToken* acceptedToken = nullptr;

    void publishAcceptedToken(QueueSubmissionToken& token)noexcept{ acceptedToken = &token; }
    void setRegions(const Span<const GpuCopyBufferTaskRegion> values)noexcept{ regions = values.data(); regionCount = values.size(); }
};

struct GpuCopyTextureTaskRegion{
    GpuGraphResourceId source;
    TextureSlice sourceSlice;
    GpuGraphResourceId destination;
    TextureSlice destinationSlice;
};

struct GpuCopyTextureTaskDesc{
    const GpuCopyTextureTaskRegion* regions = nullptr;
    usize regionCount = 0u;
    QueueSubmissionToken* acceptedToken = nullptr;

    void publishAcceptedToken(QueueSubmissionToken& token)noexcept{ acceptedToken = &token; }
};

struct GpuResolveTextureTaskRegion{
    GpuGraphResourceId source;
    TextureSubresourceSet sourceSubresources = s_AllSubresources;
    GpuGraphResourceId destination;
    TextureSubresourceSet destinationSubresources = s_AllSubresources;
};

struct GpuResolveTextureTaskDesc{
    const GpuResolveTextureTaskRegion* regions = nullptr;
    usize regionCount = 0u;
    QueueSubmissionToken* acceptedToken = nullptr;

    void publishAcceptedToken(QueueSubmissionToken& token)noexcept{ acceptedToken = &token; }
};

struct GpuTaskLifecycleHooks{
    ::InplaceFunction<96u, b8(CommandList&, const GpuTaskRecordContext&)> record = {};
    ::InplaceFunction<96u, void(QueueSubmissionToken)> accepted = {};
    ::InplaceFunction<96u, void()> discarded = {};

    template<typename Fn>
    GpuTaskLifecycleHooks& setRecord(Fn&& fn)noexcept(noexcept(record = Forward<Fn>(fn))){ record = Forward<Fn>(fn); return *this; }
    template<typename Fn>
    GpuTaskLifecycleHooks& setAccepted(Fn&& fn)noexcept(noexcept(accepted = Forward<Fn>(fn))){ accepted = Forward<Fn>(fn); return *this; }
    template<typename Fn>
    GpuTaskLifecycleHooks& setDiscarded(Fn&& fn)noexcept(noexcept(discarded = Forward<Fn>(fn))){ discarded = Forward<Fn>(fn); return *this; }
};

struct GpuUploadBufferTaskDesc{
    GpuUploadBlobId source;
    GpuGraphResourceId destination;
    u64 destinationOffsetBytes = 0u;
    ResourceStates::Mask finalState = ResourceStates::CopyDest;
    GpuTaskCommandRequirements commands = {};
    GpuTaskLifecycleHooks hooks = {};
    QueueSubmissionToken* acceptedToken = nullptr;

    constexpr GpuUploadBufferTaskDesc& setCommands(const GpuTaskCommandRequirements& value)noexcept{ commands = value; return *this; }
    GpuUploadBufferTaskDesc& setHooks(GpuTaskLifecycleHooks value)noexcept{ hooks = Move(value); return *this; }
    void publishAcceptedToken(QueueSubmissionToken& token)noexcept{ acceptedToken = &token; }
};

struct GpuUploadTextureTaskDesc{
    GpuUploadBlobId source;
    GpuGraphResourceId destination;
    u32 arraySlice = 0u;
    u32 mipLevel = 0u;
    usize rowPitch = 0u;
    usize depthPitch = 0u;
    ResourceStates::Mask finalState = ResourceStates::CopyDest;
    TextureUploadAspect::Enum aspect = TextureUploadAspect::Automatic;
    QueueSubmissionToken* acceptedToken = nullptr;

    void publishAcceptedToken(QueueSubmissionToken& token)noexcept{ acceptedToken = &token; }
};

struct GpuClearBufferTaskDesc{
    GpuGraphResourceId destination;
    u32 clearValue = 0u;
    GpuTaskCommandRequirements commands = {};
    QueueSubmissionToken* acceptedToken = nullptr;

    constexpr GpuClearBufferTaskDesc& setCommands(const GpuTaskCommandRequirements& value)noexcept{ commands = value; return *this; }
    void publishAcceptedToken(QueueSubmissionToken& token)noexcept{ acceptedToken = &token; }
};

namespace GpuClearTextureTaskValueType{
    enum Enum : u8{
        Float,
        UInt,
        Int,
        DepthStencil,

        kCount,
    };
};

using GpuClearTextureTaskRecordHook = b8(*)(void* context, CommandList& commandList, const GpuTaskRecordContext& recordContext);
using GpuClearTextureTaskDiscardedHook = void(*)(void* context);

struct GpuClearTextureTaskRecordHooks{
    void* context = nullptr;
    GpuClearTextureTaskRecordHook beforeClear = nullptr;
    GpuClearTextureTaskRecordHook afterClear = nullptr;
    GpuClearTextureTaskDiscardedHook discarded = nullptr;
    GpuTaskCommandRequirements commands = {};
};

template<typename State>
[[nodiscard]] GpuClearTextureTaskRecordHooks MakeGpuClearTextureTaskRecordHooks(State& state, const b8 beforeClear, const b8 afterClear)noexcept{
    GpuClearTextureTaskRecordHooks hooks;
    hooks.context = &state;
    if(beforeClear){
        hooks.beforeClear = [](void* rawState, CommandList& commands, const GpuTaskRecordContext& context){
            return rawState && static_cast<State*>(rawState)->beforeClear(commands, context);
        };
    }
    if(afterClear){
        hooks.afterClear = [](void* rawState, CommandList& commands, const GpuTaskRecordContext& context){
            return rawState && static_cast<State*>(rawState)->afterClear(commands, context);
        };
    }
    hooks.discarded = [](void* rawState){
        if(rawState)
            static_cast<State*>(rawState)->discarded();
    };
    return hooks;
}

struct GpuClearTextureTaskDesc{
    QueueSubmissionToken* acceptedToken = nullptr;
    GpuGraphResourceId destination;
    GpuClearTextureTaskRecordHooks recordHooks{};
    f32 depthValue = 1.f;
    TextureSubresourceSet subresources = s_AllSubresources;
    GpuClearTextureTaskValueType::Enum valueType = GpuClearTextureTaskValueType::UInt;
    u8 stencilValue = 0u;
    b8 clearDepth = false;
    b8 clearStencil = false;
    Color floatValue{};
    UIntColor uintValue{};
    IntColor intValue{};

    void publishAcceptedToken(QueueSubmissionToken& token)noexcept{ acceptedToken = &token; }
};
static constexpr usize s_GpuClearTextureTaskDescByteSize = 136u;
static_assert(sizeof(GpuClearTextureTaskDesc) == s_GpuClearTextureTaskDescByteSize, "GpuClearTextureTaskDesc should keep its compact runtime layout");

struct GpuClearTextureRectUIntTaskDesc{
    GpuGraphResourceId destination;
    TextureSubresourceSet subresources = s_AllSubresources;
    Rect rect;
    UIntColor uintValue;
    GpuClearTextureTaskRecordHooks recordHooks;
    QueueSubmissionToken* acceptedToken = nullptr;

    void publishAcceptedToken(QueueSubmissionToken& token)noexcept{ acceptedToken = &token; }
};

struct GpuReadbackBufferTaskDesc{
    GpuGraphResourceId source;
    u64 sourceOffsetBytes = 0u;
    BufferHandle stagingBuffer;
    u64 destinationOffsetBytes = 0u;
    u64 dataSizeBytes = 0u;
    GpuTaskCommandRequirements commands = {};
    GpuTaskLifecycleHooks hooks = {};
    QueueSubmissionToken* acceptedToken = nullptr;


public:
    GpuReadbackBufferTaskDesc()noexcept = default;
    GpuReadbackBufferTaskDesc(const GpuReadbackBufferTaskDesc&);
    GpuReadbackBufferTaskDesc(GpuReadbackBufferTaskDesc&&)noexcept;
    ~GpuReadbackBufferTaskDesc()noexcept;
    GpuReadbackBufferTaskDesc& operator=(const GpuReadbackBufferTaskDesc&);
    GpuReadbackBufferTaskDesc& operator=(GpuReadbackBufferTaskDesc&&)noexcept;


public:
    constexpr GpuReadbackBufferTaskDesc& setSource(const GpuGraphResourceId value)noexcept{ source = value; return *this; }
    constexpr GpuReadbackBufferTaskDesc& setSourceOffsetBytes(const u64 value)noexcept{ sourceOffsetBytes = value; return *this; }
    GpuReadbackBufferTaskDesc& setStagingBuffer(const BufferHandle& value)noexcept;
    constexpr GpuReadbackBufferTaskDesc& setDestinationOffsetBytes(const u64 value)noexcept{ destinationOffsetBytes = value; return *this; }
    constexpr GpuReadbackBufferTaskDesc& setDataSizeBytes(const u64 value)noexcept{ dataSizeBytes = value; return *this; }
    constexpr GpuReadbackBufferTaskDesc& setCommands(const GpuTaskCommandRequirements& value)noexcept{ commands = value; return *this; }
    GpuReadbackBufferTaskDesc& setHooks(GpuTaskLifecycleHooks value)noexcept{ hooks = Move(value); return *this; }
    void publishAcceptedToken(QueueSubmissionToken& token)noexcept{ acceptedToken = &token; }
};

struct GpuReadbackTextureTaskDesc{
    GpuGraphResourceId source;
    TextureSlice sourceSlice;
    StagingTextureHandle stagingTexture;
    TextureSlice destinationSlice;
    QueueSubmissionToken* acceptedToken = nullptr;


public:
    GpuReadbackTextureTaskDesc()noexcept = default;
    GpuReadbackTextureTaskDesc(const GpuReadbackTextureTaskDesc&);
    GpuReadbackTextureTaskDesc(GpuReadbackTextureTaskDesc&&)noexcept;
    ~GpuReadbackTextureTaskDesc()noexcept;
    GpuReadbackTextureTaskDesc& operator=(const GpuReadbackTextureTaskDesc&);
    GpuReadbackTextureTaskDesc& operator=(GpuReadbackTextureTaskDesc&&)noexcept;


public:
    constexpr GpuReadbackTextureTaskDesc& setSource(const GpuGraphResourceId value)noexcept{ source = value; return *this; }
    constexpr GpuReadbackTextureTaskDesc& setSourceSlice(const TextureSlice& value)noexcept{ sourceSlice = value; return *this; }
    GpuReadbackTextureTaskDesc& setStagingTexture(const StagingTextureHandle& value)noexcept;
    constexpr GpuReadbackTextureTaskDesc& setDestinationSlice(const TextureSlice& value)noexcept{ destinationSlice = value; return *this; }
    void publishAcceptedToken(QueueSubmissionToken& token)noexcept{ acceptedToken = &token; }
};

struct GpuBuildBlasTaskDesc{
    GpuGraphResourceId destination;
    const RayTracingGeometryDesc* geometries = nullptr;
    usize geometryCount = 0u;
    const GpuGraphResourceId* geometryInputBuffers = nullptr;
    usize geometryInputBufferCount = 0u;
    RayTracingAccelStructBuildFlags::Mask buildFlags = RayTracingAccelStructBuildFlags::None;
    QueueSubmissionToken* acceptedToken = nullptr;


public:
    constexpr GpuBuildBlasTaskDesc& setDestination(const GpuGraphResourceId value)noexcept{ destination = value; return *this; }
    constexpr GpuBuildBlasTaskDesc& setGeometries(const Span<const RayTracingGeometryDesc> values)noexcept{
        geometries = values.data();
        geometryCount = values.size();
        return *this;
    }
    constexpr GpuBuildBlasTaskDesc& setGeometryInputBuffers(const Span<const GpuGraphResourceId> values)noexcept{
        geometryInputBuffers = values.data();
        geometryInputBufferCount = values.size();
        return *this;
    }
    constexpr GpuBuildBlasTaskDesc& setBuildFlags(const RayTracingAccelStructBuildFlags::Mask value)noexcept{ buildFlags = value; return *this; }
    void publishAcceptedToken(QueueSubmissionToken& token)noexcept{ acceptedToken = &token; }
};

struct GpuBuildTlasTaskDesc{
    GpuGraphResourceId destination;
    const RayTracingInstanceDesc* instances = nullptr;
    GpuGraphResourceId instanceBuffer;
    u64 instanceBufferOffsetBytes = 0u;
    usize instanceCount = 0u;
    const GpuGraphResourceId* referencedBlases = nullptr;
    usize referencedBlasCount = 0u;
    RayTracingAccelStructBuildFlags::Mask buildFlags = RayTracingAccelStructBuildFlags::None;
    QueueSubmissionToken* acceptedToken = nullptr;


public:
    constexpr GpuBuildTlasTaskDesc& setDestination(const GpuGraphResourceId value)noexcept{ destination = value; return *this; }
    constexpr GpuBuildTlasTaskDesc& setInstances(const Span<const RayTracingInstanceDesc> values)noexcept{
        instances = values.data();
        instanceCount = values.size();
        instanceBuffer = {};
        instanceBufferOffsetBytes = 0u;
        return *this;
    }
    constexpr GpuBuildTlasTaskDesc& setInstanceBuffer(const GpuGraphResourceId buffer, const u64 offsetBytes, const usize count)noexcept{
        instanceBuffer = buffer;
        instanceBufferOffsetBytes = offsetBytes;
        instanceCount = count;
        instances = nullptr;
        return *this;
    }
    constexpr GpuBuildTlasTaskDesc& setReferencedBlases(const Span<const GpuGraphResourceId> values)noexcept{
        referencedBlases = values.data();
        referencedBlasCount = values.size();
        return *this;
    }
    constexpr GpuBuildTlasTaskDesc& setBuildFlags(const RayTracingAccelStructBuildFlags::Mask value)noexcept{ buildFlags = value; return *this; }
    void publishAcceptedToken(QueueSubmissionToken& token)noexcept{ acceptedToken = &token; }
};

struct GpuComputePassTaskDesc{
    GpuGraphPipelineId pipeline;
    GpuDescriptorHeap* descriptorHeap = nullptr;
    Span<const GpuDescriptorHandle> accelStructHandles;
    const void* pushConstantsData = nullptr;
    usize pushConstantsSizeBytes = 0u;
    u32 groupsX = 0u;
    u32 groupsY = 1u;
    u32 groupsZ = 1u;
    GpuGraphResourceId indirectParams;
    u64 indirectOffsetBytes = 0u;
    QueueSubmissionToken* acceptedToken = nullptr;


public:
    constexpr GpuComputePassTaskDesc& setPipeline(const GpuGraphPipelineId value)noexcept{ pipeline = value; return *this; }
    constexpr GpuComputePassTaskDesc& setDescriptorHeap(GpuDescriptorHeap* const heap, const Span<const GpuDescriptorHandle> accelStructs = {})noexcept{
        descriptorHeap = heap;
        accelStructHandles = accelStructs;
        return *this;
    }
    constexpr GpuComputePassTaskDesc& setDescriptorHeap(GpuDescriptorHeap& heap, const Span<const GpuDescriptorHandle> accelStructs = {})noexcept{
        return setDescriptorHeap(&heap, accelStructs);
    }
    constexpr GpuComputePassTaskDesc& setPushConstants(const void* const data, const usize sizeBytes)noexcept{
        pushConstantsData = data;
        pushConstantsSizeBytes = sizeBytes;
        return *this;
    }
    template<typename T>
        requires IsTriviallyCopyable_V<T>
    constexpr GpuComputePassTaskDesc& setPushValue(const T& value)noexcept{
        return setPushConstants(&value, sizeof(T));
    }
    constexpr GpuComputePassTaskDesc& setDispatch(const u32 x, const u32 y = 1u, const u32 z = 1u)noexcept{
        groupsX = x;
        groupsY = y;
        groupsZ = z;
        indirectParams = {};
        indirectOffsetBytes = 0u;
        return *this;
    }
    constexpr GpuComputePassTaskDesc& setDispatchIndirect(const GpuGraphResourceId buffer, const u64 offsetBytes = 0u)noexcept{
        indirectParams = buffer;
        indirectOffsetBytes = offsetBytes;
        groupsX = 0u;
        return *this;
    }
    void publishAcceptedToken(QueueSubmissionToken& token)noexcept{ acceptedToken = &token; }
};

struct GpuGraphicsVertexBufferBinding{
    GpuGraphResourceId resource;
    u32 slot = 0u;
    u64 offset = 0u;
};

namespace GpuGraphicsDrawMode{
    enum Enum : u8{
        Draw,
        DrawIndexed,
        DrawIndirect,
        DrawIndexedIndirect,

        kCount,
    };
};

struct GpuGraphicsPassTaskDesc{
    GpuGraphPipelineId pipeline;
    FramebufferHandle framebuffer;
    GpuDescriptorHeap* descriptorHeap = nullptr;
    Span<const GpuDescriptorHandle> accelStructHandles;
    ViewportState viewport;
    Color blendConstantColor{};
    u8 dynamicStencilRefValue = 0u;
    b8 endRenderPassAfterDraw = true;
    const GpuGraphicsVertexBufferBinding* vertexBuffers = nullptr;
    usize vertexBufferCount = 0u;
    GpuGraphResourceId indexBuffer;
    Format::Enum indexFormat = Format::UNKNOWN;
    u32 indexOffset = 0u;
    const void* pushConstantsData = nullptr;
    usize pushConstantsSizeBytes = 0u;
    GpuGraphicsDrawMode::Enum drawMode = GpuGraphicsDrawMode::Draw;
    DrawArguments drawArguments;
    GpuGraphResourceId indirectParams;
    u64 indirectOffsetBytes = 0u;
    u32 indirectDrawCount = 1u;
    QueueSubmissionToken* acceptedToken = nullptr;


public:
    GpuGraphicsPassTaskDesc()noexcept = default;
    GpuGraphicsPassTaskDesc(const GpuGraphicsPassTaskDesc&);
    GpuGraphicsPassTaskDesc(GpuGraphicsPassTaskDesc&&)noexcept;
    ~GpuGraphicsPassTaskDesc()noexcept;
    GpuGraphicsPassTaskDesc& operator=(const GpuGraphicsPassTaskDesc&);
    GpuGraphicsPassTaskDesc& operator=(GpuGraphicsPassTaskDesc&&)noexcept;


public:
    constexpr GpuGraphicsPassTaskDesc& setPipeline(const GpuGraphPipelineId value)noexcept{ pipeline = value; return *this; }
    GpuGraphicsPassTaskDesc& setFramebuffer(const FramebufferHandle& value)noexcept;
    constexpr GpuGraphicsPassTaskDesc& setDescriptorHeap(GpuDescriptorHeap* const heap, const Span<const GpuDescriptorHandle> accelStructs = {})noexcept{
        descriptorHeap = heap;
        accelStructHandles = accelStructs;
        return *this;
    }
    constexpr GpuGraphicsPassTaskDesc& setDescriptorHeap(GpuDescriptorHeap& heap, const Span<const GpuDescriptorHandle> accelStructs = {})noexcept{
        return setDescriptorHeap(&heap, accelStructs);
    }
    GpuGraphicsPassTaskDesc& setViewport(const ViewportState& value)noexcept{ viewport = value; return *this; }
    constexpr GpuGraphicsPassTaskDesc& setBlendConstantColor(const Color& value)noexcept{ blendConstantColor = value; return *this; }
    constexpr GpuGraphicsPassTaskDesc& setDynamicStencilRefValue(const u8 value)noexcept{ dynamicStencilRefValue = value; return *this; }
    constexpr GpuGraphicsPassTaskDesc& setEndRenderPassAfterDraw(const b8 value)noexcept{ endRenderPassAfterDraw = value; return *this; }
    constexpr GpuGraphicsPassTaskDesc& setVertexBuffers(const Span<const GpuGraphicsVertexBufferBinding> values)noexcept{
        vertexBuffers = values.data();
        vertexBufferCount = values.size();
        return *this;
    }
    constexpr GpuGraphicsPassTaskDesc& setIndexBuffer(const GpuGraphResourceId buffer, const Format::Enum format, const u32 offset = 0u)noexcept{
        indexBuffer = buffer;
        indexFormat = format;
        indexOffset = offset;
        return *this;
    }
    constexpr GpuGraphicsPassTaskDesc& setPushConstants(const void* const data, const usize sizeBytes)noexcept{
        pushConstantsData = data;
        pushConstantsSizeBytes = sizeBytes;
        return *this;
    }
    template<typename T>
        requires IsTriviallyCopyable_V<T>
    constexpr GpuGraphicsPassTaskDesc& setPushValue(const T& value)noexcept{
        return setPushConstants(&value, sizeof(T));
    }
    constexpr GpuGraphicsPassTaskDesc& setDraw(const DrawArguments& args)noexcept{
        drawMode = GpuGraphicsDrawMode::Draw;
        drawArguments = args;
        return *this;
    }
    constexpr GpuGraphicsPassTaskDesc& setDrawIndexed(const DrawArguments& args)noexcept{
        drawMode = GpuGraphicsDrawMode::DrawIndexed;
        drawArguments = args;
        return *this;
    }
    constexpr GpuGraphicsPassTaskDesc& setDrawIndirect(const GpuGraphResourceId buffer, const u64 offsetBytes = 0u, const u32 drawCount = 1u)noexcept{
        drawMode = GpuGraphicsDrawMode::DrawIndirect;
        indirectParams = buffer;
        indirectOffsetBytes = offsetBytes;
        indirectDrawCount = drawCount;
        return *this;
    }
    constexpr GpuGraphicsPassTaskDesc& setDrawIndexedIndirect(const GpuGraphResourceId buffer, const u64 offsetBytes = 0u, const u32 drawCount = 1u)noexcept{
        drawMode = GpuGraphicsDrawMode::DrawIndexedIndirect;
        indirectParams = buffer;
        indirectOffsetBytes = offsetBytes;
        indirectDrawCount = drawCount;
        return *this;
    }
    void publishAcceptedToken(QueueSubmissionToken& token)noexcept{ acceptedToken = &token; }
};

struct GpuMeshletPassTaskDesc{
    GpuGraphPipelineId pipeline;
    FramebufferHandle framebuffer;
    GpuDescriptorHeap* descriptorHeap = nullptr;
    Span<const GpuDescriptorHandle> accelStructHandles;
    ViewportState viewport;
    Color blendConstantColor{};
    u8 dynamicStencilRefValue = 0u;
    b8 endRenderPassAfterDraw = true;
    const void* pushConstantsData = nullptr;
    usize pushConstantsSizeBytes = 0u;
    u32 groupsX = 0u;
    u32 groupsY = 1u;
    u32 groupsZ = 1u;
    GpuGraphResourceId indirectParams;
    u64 indirectOffsetBytes = 0u;
    u32 indirectDrawCount = 1u;
    QueueSubmissionToken* acceptedToken = nullptr;


public:
    GpuMeshletPassTaskDesc()noexcept = default;
    GpuMeshletPassTaskDesc(const GpuMeshletPassTaskDesc&);
    GpuMeshletPassTaskDesc(GpuMeshletPassTaskDesc&&)noexcept;
    ~GpuMeshletPassTaskDesc()noexcept;
    GpuMeshletPassTaskDesc& operator=(const GpuMeshletPassTaskDesc&);
    GpuMeshletPassTaskDesc& operator=(GpuMeshletPassTaskDesc&&)noexcept;


public:
    constexpr GpuMeshletPassTaskDesc& setPipeline(const GpuGraphPipelineId value)noexcept{ pipeline = value; return *this; }
    GpuMeshletPassTaskDesc& setFramebuffer(const FramebufferHandle& value)noexcept;
    constexpr GpuMeshletPassTaskDesc& setDescriptorHeap(GpuDescriptorHeap* const heap, const Span<const GpuDescriptorHandle> accelStructs = {})noexcept{
        descriptorHeap = heap;
        accelStructHandles = accelStructs;
        return *this;
    }
    constexpr GpuMeshletPassTaskDesc& setDescriptorHeap(GpuDescriptorHeap& heap, const Span<const GpuDescriptorHandle> accelStructs = {})noexcept{
        return setDescriptorHeap(&heap, accelStructs);
    }
    GpuMeshletPassTaskDesc& setViewport(const ViewportState& value)noexcept{ viewport = value; return *this; }
    constexpr GpuMeshletPassTaskDesc& setBlendConstantColor(const Color& value)noexcept{ blendConstantColor = value; return *this; }
    constexpr GpuMeshletPassTaskDesc& setDynamicStencilRefValue(const u8 value)noexcept{ dynamicStencilRefValue = value; return *this; }
    constexpr GpuMeshletPassTaskDesc& setEndRenderPassAfterDraw(const b8 value)noexcept{ endRenderPassAfterDraw = value; return *this; }
    constexpr GpuMeshletPassTaskDesc& setPushConstants(const void* const data, const usize sizeBytes)noexcept{
        pushConstantsData = data;
        pushConstantsSizeBytes = sizeBytes;
        return *this;
    }
    template<typename T>
        requires IsTriviallyCopyable_V<T>
    constexpr GpuMeshletPassTaskDesc& setPushValue(const T& value)noexcept{
        return setPushConstants(&value, sizeof(T));
    }
    constexpr GpuMeshletPassTaskDesc& setDispatchMesh(const u32 x, const u32 y = 1u, const u32 z = 1u)noexcept{
        groupsX = x;
        groupsY = y;
        groupsZ = z;
        indirectParams = {};
        indirectOffsetBytes = 0u;
        return *this;
    }
    constexpr GpuMeshletPassTaskDesc& setDispatchMeshIndirect(const GpuGraphResourceId buffer, const u64 offsetBytes = 0u, const u32 drawCount = 1u)noexcept{
        indirectParams = buffer;
        indirectOffsetBytes = offsetBytes;
        indirectDrawCount = drawCount;
        groupsX = 0u;
        return *this;
    }
    void publishAcceptedToken(QueueSubmissionToken& token)noexcept{ acceptedToken = &token; }
};

struct GpuRayTracingPassTaskDesc{
    GpuGraphPipelineId pipeline;
    RayTracingShaderTableHandle shaderTable;
    GpuDescriptorHeap* descriptorHeap = nullptr;
    Span<const GpuDescriptorHandle> accelStructHandles;
    const void* pushConstantsData = nullptr;
    usize pushConstantsSizeBytes = 0u;
    RayTracingDispatchRaysArguments dispatchArguments;
    QueueSubmissionToken* acceptedToken = nullptr;


public:
    GpuRayTracingPassTaskDesc()noexcept = default;
    GpuRayTracingPassTaskDesc(const GpuRayTracingPassTaskDesc&);
    GpuRayTracingPassTaskDesc(GpuRayTracingPassTaskDesc&&)noexcept;
    ~GpuRayTracingPassTaskDesc()noexcept;
    GpuRayTracingPassTaskDesc& operator=(const GpuRayTracingPassTaskDesc&);
    GpuRayTracingPassTaskDesc& operator=(GpuRayTracingPassTaskDesc&&)noexcept;


public:
    constexpr GpuRayTracingPassTaskDesc& setPipeline(const GpuGraphPipelineId value)noexcept{ pipeline = value; return *this; }
    GpuRayTracingPassTaskDesc& setShaderTable(const RayTracingShaderTableHandle& value)noexcept;
    constexpr GpuRayTracingPassTaskDesc& setDescriptorHeap(GpuDescriptorHeap* const heap, const Span<const GpuDescriptorHandle> accelStructs = {})noexcept{
        descriptorHeap = heap;
        accelStructHandles = accelStructs;
        return *this;
    }
    constexpr GpuRayTracingPassTaskDesc& setDescriptorHeap(GpuDescriptorHeap& heap, const Span<const GpuDescriptorHandle> accelStructs = {})noexcept{
        return setDescriptorHeap(&heap, accelStructs);
    }
    constexpr GpuRayTracingPassTaskDesc& setPushConstants(const void* const data, const usize sizeBytes)noexcept{
        pushConstantsData = data;
        pushConstantsSizeBytes = sizeBytes;
        return *this;
    }
    template<typename T>
        requires IsTriviallyCopyable_V<T>
    constexpr GpuRayTracingPassTaskDesc& setPushValue(const T& value)noexcept{
        return setPushConstants(&value, sizeof(T));
    }
    constexpr GpuRayTracingPassTaskDesc& setDispatchArguments(const RayTracingDispatchRaysArguments& value)noexcept{
        dispatchArguments = value;
        return *this;
    }
    constexpr GpuRayTracingPassTaskDesc& setDispatchDimensions(const u32 width, const u32 height = 1u, const u32 depth = 1u)noexcept{
        dispatchArguments.setDimensions(width, height, depth);
        return *this;
    }
    void publishAcceptedToken(QueueSubmissionToken& token)noexcept{ acceptedToken = &token; }
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

