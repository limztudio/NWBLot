// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "pipeline.h"

#include <global/simd/vector.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class GpuNativePacketRecorder;
class CommandListResourceSelection;

namespace CommandQueue{
    static constexpr u8 s_CommandQueueGraphicsBase = 0;
    enum Enum : u8{
        Graphics = s_CommandQueueGraphicsBase,
        Compute,
        Transfer,

        kCount
    };
};

inline constexpr usize s_QueueClassCount = static_cast<usize>(CommandQueue::kCount);

struct GpuPhysicalQueueId{
    u16 index = Limit<u16>::s_Max;
    u16 deviceGeneration = 0u;


public:
    [[nodiscard]] constexpr b8 valid()const noexcept{
        return index != Limit<u16>::s_Max && deviceGeneration != 0u;
    }
};
inline constexpr b8 operator==(const GpuPhysicalQueueId& lhs, const GpuPhysicalQueueId& rhs)noexcept{
    return lhs.index == rhs.index && lhs.deviceGeneration == rhs.deviceGeneration;
}

inline constexpr b8 operator!=(const GpuPhysicalQueueId& lhs, const GpuPhysicalQueueId& rhs)noexcept{
    return !(lhs == rhs);
}

struct QueueSubmissionToken{
    u64 value = 0;
    u16 physicalQueueIndex = Limit<u16>::s_Max;
    u16 deviceGeneration = 0u;
    CommandQueue::Enum queue = CommandQueue::kCount;


public:
    [[nodiscard]] constexpr b8 valid()const noexcept{
        return static_cast<u32>(queue) < static_cast<u32>(CommandQueue::kCount) && value != 0u;
    }

    [[nodiscard]] constexpr b8 hasPhysicalQueueIdentity()const noexcept{
        return physicalQueueIndex != Limit<u16>::s_Max && deviceGeneration != 0u;
    }

    [[nodiscard]] constexpr b8 matchesPhysicalQueue(const u16 index, const u16 generation)const noexcept{
        return hasPhysicalQueueIdentity() && physicalQueueIndex == index && deviceGeneration == generation;
    }
};

[[nodiscard]] inline constexpr b8 operator==(const QueueSubmissionToken& lhs, const QueueSubmissionToken& rhs)noexcept{
    return lhs.queue == rhs.queue && lhs.value == rhs.value && lhs.physicalQueueIndex == rhs.physicalQueueIndex && lhs.deviceGeneration == rhs.deviceGeneration;
}
[[nodiscard]] inline constexpr b8 operator!=(const QueueSubmissionToken& lhs, const QueueSubmissionToken& rhs)noexcept{
    return !(lhs == rhs);
}

struct GpuHostSignalToken{
    u64 value = 0u;
    u32 slotIndex = Limit<u32>::s_Max;
    u16 deviceGeneration = 0u;


public:
    [[nodiscard]] constexpr b8 valid()const noexcept{
        return value != 0u && slotIndex != Limit<u32>::s_Max && deviceGeneration != 0u;
    }
};

[[nodiscard]] inline constexpr b8 operator==(const GpuHostSignalToken& lhs, const GpuHostSignalToken& rhs)noexcept{
    return lhs.value == rhs.value && lhs.slotIndex == rhs.slotIndex && lhs.deviceGeneration == rhs.deviceGeneration;
}
[[nodiscard]] inline constexpr b8 operator!=(const GpuHostSignalToken& lhs, const GpuHostSignalToken& rhs)noexcept{
    return !(lhs == rhs);
}

using CommandListSubmissionAcceptedCallback = void(*)(void* context, const QueueSubmissionToken& submissionToken)noexcept;
using CommandListSubmissionDiscardedCallback = void(*)(void* context)noexcept;

struct CommandListSubmissionCallback{
    void* context = nullptr;
    CommandListSubmissionAcceptedCallback onAccepted = nullptr;
    CommandListSubmissionDiscardedCallback onDiscarded = nullptr;


public:
    [[nodiscard]] constexpr b8 valid()const noexcept{
        return onAccepted != nullptr || onDiscarded != nullptr;
    }
};

using GpuResourceDestructionCallback = void(*)(void* context, u64 resourceInstanceId)noexcept;

struct GpuQueueTimelineSnapshot{
    GpuPhysicalQueueId queue;
    u64 submittedValue = 0u;
    u64 completedValue = 0u;


public:
    [[nodiscard]] constexpr b8 valid(const u64 minimumCompletedValue = 0u)const noexcept{
        return queue.valid() && minimumCompletedValue <= completedValue && completedValue <= submittedValue;
    }

    [[nodiscard]] constexpr u64 pendingSubmissionCount()const noexcept{
        return valid() ? submittedValue - completedValue : 0u;
    }
};

namespace GpuQueueCapability{
    static constexpr u8 s_GpuQueueCapabilityNoneBase = 0u;
    enum Mask : u8{
        None = s_GpuQueueCapabilityNoneBase,
        Transfer = 1u << 0u,
        Compute = 1u << 1u,
        Graphics = 1u << 2u,
    };
    static constexpr u8 s_KnownCapabilityBits = static_cast<u8>(Transfer) | static_cast<u8>(Compute) | static_cast<u8>(Graphics);

    NWB_DEFINE_GRAPHICS_MASK_OPERATORS(Mask)
};

struct GpuPhysicalQueueInfo{
    u32 familyIndex = Limit<u32>::s_Max;
    u32 queueIndex = 0u;
    u32 timestampValidBits = 0u;
    GpuPhysicalQueueId id;
    CommandQueue::Enum queueClass = CommandQueue::kCount;
    GpuQueueCapability::Mask capabilities = GpuQueueCapability::None;
    b8 dedicated = false;
};

struct GpuPhysicalQueueTopology{
    const GpuPhysicalQueueInfo* queues = nullptr;
    usize queueCount = 0u;


public:
    void setQueues(Span<const GpuPhysicalQueueInfo> values)noexcept{
        queues = values.data();
        queueCount = values.size();
    }
    [[nodiscard]] Span<const GpuPhysicalQueueInfo> queueSpan()const noexcept{
        return queues ? Span<const GpuPhysicalQueueInfo>(queues, queueCount) : Span<const GpuPhysicalQueueInfo>();
    }
};

struct GpuCommandArenaStatistics{
    u64 workerArenaCount = 0u;
    u64 commandPoolEpochCount = 0u;
    u64 pendingCommandPoolEpochCount = 0u;
    u64 currentCommandBufferCount = 0u;
    u64 highWaterCommandBufferCount = 0u;
    u64 reusableCommandBufferCount = 0u;
    u64 leasedCommandBufferCount = 0u;
    u64 pendingCommandBufferCount = 0u;
    u64 growthEventCount = 0u;
    u64 resetEventCount = 0u;
    u64 nativeHandleStorageLowerBoundBytes = 0u;
    GpuPhysicalQueueId queue;


public:
    [[nodiscard]] b8 valid()const noexcept{ return queue.valid(); }
};

struct GpuCommandArenaWorkerStatistics{
    u64 recordingWorkerDomain = 0u;
    u64 commandPoolEpochCount = 0u;
    u64 pendingCommandPoolEpochCount = 0u;
    u64 currentCommandBufferCount = 0u;
    u64 highWaterCommandBufferCount = 0u;
    u64 reusableCommandBufferCount = 0u;
    u64 leasedCommandBufferCount = 0u;
    u64 pendingCommandBufferCount = 0u;
    u64 growthEventCount = 0u;
    u64 resetEventCount = 0u;
    u64 nativeHandleStorageLowerBoundBytes = 0u;
    GpuPhysicalQueueId queue;
    u32 recordingWorkerIndex = 0u;


public:
    [[nodiscard]] b8 valid()const noexcept{ return queue.valid(); }
};

typedef GraphicsBackend::Handle<TimerQuery> TimerQueryHandle;

struct TimerQueryRecordingEndpoints{
    b8 recordsBegin = false;
    b8 recordsEnd = false;
};

struct TimerQueryRecordingToken{
    TimerQuery* query = nullptr;
    u64 queryIncarnation = 0u;
    u64 generation = 0u;
    u64 resetAuthorizationGeneration = 0u;
    GpuPhysicalQueueId physicalQueue;


public:
    [[nodiscard]] constexpr b8 valid()const noexcept{
        return query != nullptr && physicalQueue.valid() && queryIncarnation != 0u && generation != 0u;
    }
};

struct CommandMarkerRecordingToken{
    u64 recordingLeaseSerial = 0u;
    u64 nativeRecordingID = 0u;
    u64 markerSerial = 0u;


public:
    [[nodiscard]] constexpr b8 valid()const noexcept{
        return recordingLeaseSerial != 0u && nativeRecordingID != 0u && markerSerial != 0u;
    }
};

struct TimerQueryResult{
    static constexpr u32 s_FullWidthBits = 64u;
    static constexpr u32 s_MinComparableWidthBits = 48u;

    u64 beginTicks = 0u;
    u64 endTicks = 0u;
    f64 secondsPerTick = 0.0;
    GpuPhysicalQueueId physicalQueue;
    u32 timestampValidBits = 0u;
    b8 comparableAcrossSubmissions = false;


public:
    [[nodiscard]] constexpr b8 valid()const noexcept{
        return timestampValidBits > 0u && timestampValidBits <= s_FullWidthBits && secondsPerTick > 0.0;
    }

    [[nodiscard]] constexpr u64 timestampMask()const noexcept{
        if(!valid())
            return 0u;
        return timestampValidBits == s_FullWidthBits ? Limit<u64>::s_Max : (static_cast<u64>(1u) << timestampValidBits) - 1u;
    }

    [[nodiscard]] constexpr u64 maskedBeginTicks()const noexcept{ return beginTicks & timestampMask(); }

    [[nodiscard]] constexpr u64 maskedEndTicks()const noexcept{ return endTicks & timestampMask(); }

    [[nodiscard]] constexpr u64 durationTicks()const noexcept{
        const u64 mask = timestampMask();
        if(mask == 0u)
            return 0u;

        const u64 duration = (endTicks & mask) - (beginTicks & mask);
        return timestampValidBits == s_FullWidthBits ? duration : duration & mask;
    }

    [[nodiscard]] constexpr f64 durationSeconds()const noexcept{
        return static_cast<f64>(durationTicks()) * secondsPerTick;
    }

    [[nodiscard]] b8 hasComparableRange()const noexcept{
        return valid() && comparableAcrossSubmissions && timestampValidBits >= s_MinComparableWidthBits && physicalQueue.valid() && maskedBeginTicks() <= maskedEndTicks();
    }
};

class CommandListResourceStateHandoff final : NoCopy{
    friend class GraphicsBackend::CommandList;
    friend class GpuNativePacketRecorder;
    friend class GpuPersistentStateTracker;
    friend class GpuInitialStateHandoffValidation;
    friend class GpuBufferStateFanIn;
    friend class GpuTextureStateFanIn;


private:
    struct TextureState{
        Texture* texture = nullptr;
        GpuPhysicalQueueId ownerQueue;
        GpuPhysicalQueueId releaseDestinationQueue;
        ResourceStates::Mask state = ResourceStates::Unknown;
        ResourceQueueSharing::Mask queueSharing = ResourceQueueSharing::Exclusive;
        MipLevel mipLevel = 0;
        ArraySlice arraySlice = 0;
    };

    struct BufferState{
        Buffer* buffer = nullptr;
        BufferRange range = s_EntireBuffer;
        GpuPhysicalQueueId ownerQueue;
        GpuPhysicalQueueId releaseDestinationQueue;
        ResourceStates::Mask state = ResourceStates::Unknown;
        ResourceQueueSharing::Mask queueSharing = ResourceQueueSharing::Exclusive;
    };

    struct PermanentTextureState{
        Texture* texture = nullptr;
        GpuPhysicalQueueId ownerQueue;
        GpuPhysicalQueueId releaseDestinationQueue;
        ResourceStates::Mask state = ResourceStates::Unknown;
        ResourceQueueSharing::Mask queueSharing = ResourceQueueSharing::Exclusive;
    };


public:
    explicit CommandListResourceStateHandoff(GraphicsArena& arena)noexcept
        : m_textureStates(arena)
        , m_bufferStates(arena)
        , m_permanentTextureStates(arena)
        , m_permanentBufferStates(arena)
    {}


public:
    void reset()noexcept;

    [[nodiscard]] b8 valid()const noexcept{ return m_valid; }

    [[nodiscard]] u16 deviceGeneration()const noexcept{ return m_deviceGeneration; }
    [[nodiscard]] b8 validForDeviceGeneration(const u16 deviceGeneration)const noexcept{
        return m_valid && deviceGeneration != 0u && m_deviceGeneration == deviceGeneration;
    }

    [[nodiscard]] b8 buildFanIn(const CommandListResourceStateHandoff& base, const CommandListResourceStateHandoff* const* branches, usize branchCount, Alloc::ScratchArena& scratchArena);

    [[nodiscard]] b8 buildResourceSubset(Alloc::ScratchArena& scratchArena, Texture* const* textures, Buffer* const* buffers, const CommandListResourceStateHandoff& source, usize textureCount, usize bufferCount);
    [[nodiscard]] b8 buildResourceSubset(const CommandListResourceStateHandoff& source, const CommandListResourceSelection& selection);
    [[nodiscard]] b8 buildTextureRangeSubset(const CommandListResourceStateHandoff& source, TextureSubresourceSet subresources, Texture* texture);
    [[nodiscard]] b8 buildBufferRangeSubset(const CommandListResourceStateHandoff& source, BufferRange range, Buffer* buffer);
    [[nodiscard]] b8 coversTextureRangeWithOwnership(Texture* texture, TextureSubresourceSet subresources, GpuPhysicalQueueId expectedOwnerQueue, GpuPhysicalQueueId expectedReleaseDestinationQueue)const noexcept;
    [[nodiscard]] b8 coversBufferWithOwnership(Buffer* buffer, GpuPhysicalQueueId expectedOwnerQueue, GpuPhysicalQueueId expectedReleaseDestinationQueue, BufferRange range = s_EntireBuffer)const noexcept;
    [[nodiscard]] b8 coversBufferWithOwnership(Buffer& buffer, GpuPhysicalQueueId expectedOwnerQueue, GpuPhysicalQueueId expectedReleaseDestinationQueue, BufferRange range = s_EntireBuffer)const noexcept{
        return coversBufferWithOwnership(&buffer, expectedOwnerQueue, expectedReleaseDestinationQueue, range);
    }
    [[nodiscard]] b8 copyFrom(const CommandListResourceStateHandoff& source);
    [[nodiscard]] b8 exchangeSnapshot(CommandListResourceStateHandoff& snapshot)noexcept;
    [[nodiscard]] b8 hasPendingBufferReleases()const noexcept;
    [[nodiscard]] b8 empty()const noexcept{
        return m_textureStates.empty() && m_bufferStates.empty() && m_permanentTextureStates.empty() && m_permanentBufferStates.empty();
    }


private:
    GraphicsVector<TextureState> m_textureStates;
    GraphicsVector<BufferState> m_bufferStates;
    GraphicsVector<PermanentTextureState> m_permanentTextureStates;
    GraphicsVector<BufferState> m_permanentBufferStates;
    u16 m_deviceGeneration = 0u;
    b8 m_valid = false;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace RenderPassLoadAction{
    enum Enum : u8{
        Load,
        Clear,
        Discard,
        kCount,
    };
};

namespace RenderPassStoreAction{
    enum Enum : u8{
        Store,
        Discard,
        None,
        kCount,
    };
};

struct RenderPassAttachmentActions{
    RenderPassLoadAction::Enum loadAction = RenderPassLoadAction::Load;
    RenderPassStoreAction::Enum storeAction = RenderPassStoreAction::Store;
};

struct RenderPassParameters{
    Array<Color, s_MaxRenderTargets> colorClearValues{};
    Array<RenderPassAttachmentActions, s_MaxRenderTargets> colorAttachmentActions{};
    RenderPassAttachmentActions depthAttachmentActions;
    RenderPassAttachmentActions stencilAttachmentActions;
    f32 depthClearValue = s_DepthClearValue;
    u8 stencilClearValue = 0;
    Rect renderArea{};
};

struct VertexBufferBinding{
    Buffer* buffer = nullptr;
    u64 offset = 0;
    u32 slot = 0;


public:
    constexpr VertexBufferBinding& setBuffer(Buffer* value)noexcept{ buffer = value; return *this; }
    constexpr VertexBufferBinding& setBuffer(Buffer& value)noexcept{ buffer = &value; return *this; }

    constexpr VertexBufferBinding& setSlot(u32 value)noexcept{ slot = value; return *this; }

    constexpr VertexBufferBinding& setOffset(u64 value)noexcept{ offset = value; return *this; }
};
inline b8 operator==(const VertexBufferBinding& lhs, const VertexBufferBinding& rhs)noexcept{
    return lhs.buffer == rhs.buffer && lhs.offset == rhs.offset && lhs.slot == rhs.slot;
}

inline b8 operator!=(const VertexBufferBinding& lhs, const VertexBufferBinding& rhs)noexcept{ return !(lhs == rhs); }

struct IndexBufferBinding{
    Buffer* buffer = nullptr;
    u32 offset = 0;
    Format::Enum format = Format::UNKNOWN;


public:
    constexpr IndexBufferBinding& setBuffer(Buffer* value)noexcept{ buffer = value; return *this; }
    constexpr IndexBufferBinding& setBuffer(Buffer& value)noexcept{ buffer = &value; return *this; }

    constexpr IndexBufferBinding& setFormat(Format::Enum value)noexcept{ format = value; return *this; }

    constexpr IndexBufferBinding& setOffset(u32 value)noexcept{ offset = value; return *this; }
};
inline b8 operator==(const IndexBufferBinding& lhs, const IndexBufferBinding& rhs)noexcept{
    return lhs.buffer == rhs.buffer && lhs.offset == rhs.offset && lhs.format == rhs.format;
}

inline b8 operator!=(const IndexBufferBinding& lhs, const IndexBufferBinding& rhs)noexcept{ return !(lhs == rhs); }

struct GraphicsState{
    GraphicsPipeline* pipeline = nullptr;
    Framebuffer* framebuffer = nullptr;
    ViewportState viewport;
    u8 dynamicStencilRefValue = 0;
    Color blendConstantColor{};
    FixedVector<VertexBufferBinding, s_MaxVertexAttributes> vertexBuffers;
    IndexBufferBinding indexBuffer;

    Buffer* indirectParams = nullptr;


public:
    constexpr GraphicsState& setPipeline(GraphicsPipeline* value)noexcept{ pipeline = value; return *this; }
    constexpr GraphicsState& setPipeline(GraphicsPipeline& value)noexcept{ pipeline = &value; return *this; }

    constexpr GraphicsState& setFramebuffer(Framebuffer* value)noexcept{ framebuffer = value; return *this; }
    constexpr GraphicsState& setFramebuffer(Framebuffer& value)noexcept{ framebuffer = &value; return *this; }

    constexpr GraphicsState& setViewport(const ViewportState& value)noexcept{ viewport = value; return *this; }

    constexpr GraphicsState& setBlendConstantColor(const Color& value)noexcept{ blendConstantColor = value; return *this; }

    constexpr GraphicsState& setDynamicStencilRefValue(u8 value)noexcept{ dynamicStencilRefValue = value; return *this; }

    GraphicsState& addVertexBuffer(const VertexBufferBinding& value){ vertexBuffers.push_back(value); return *this; }

    constexpr GraphicsState& setIndexBuffer(const IndexBufferBinding& value)noexcept{ indexBuffer = value; return *this; }

    constexpr GraphicsState& setIndirectParams(Buffer* value)noexcept{ indirectParams = value; return *this; }
    constexpr GraphicsState& setIndirectParams(Buffer& value)noexcept{ indirectParams = &value; return *this; }
};

struct DrawArguments{
    u32 vertexCount = 0;
    u32 instanceCount = 1;
    u32 startIndexLocation = 0;
    u32 startVertexLocation = 0;
    u32 startInstanceLocation = 0;


public:
    constexpr DrawArguments& setVertexCount(u32 value)noexcept{ vertexCount = value; return *this; }

    constexpr DrawArguments& setInstanceCount(u32 value)noexcept{ instanceCount = value; return *this; }

    constexpr DrawArguments& setStartIndexLocation(u32 value)noexcept{ startIndexLocation = value; return *this; }

    constexpr DrawArguments& setStartVertexLocation(u32 value)noexcept{ startVertexLocation = value; return *this; }

    constexpr DrawArguments& setStartInstanceLocation(u32 value)noexcept{ startInstanceLocation = value; return *this; }
};

struct DrawIndirectArguments{
    u32 vertexCount = 0;
    u32 instanceCount = 1;
    u32 startVertexLocation = 0;
    u32 startInstanceLocation = 0;


public:
    constexpr DrawIndirectArguments& setVertexCount(u32 value)noexcept{ vertexCount = value; return *this; }

    constexpr DrawIndirectArguments& setInstanceCount(u32 value)noexcept{ instanceCount = value; return *this; }

    constexpr DrawIndirectArguments& setStartVertexLocation(u32 value)noexcept{ startVertexLocation = value; return *this; }

    constexpr DrawIndirectArguments& setStartInstanceLocation(u32 value)noexcept{ startInstanceLocation = value; return *this; }
};

struct DrawIndexedIndirectArguments{
    u32 indexCount = 0;
    u32 instanceCount = 1;
    u32 startIndexLocation = 0;
    i32  baseVertexLocation = 0;
    u32 startInstanceLocation = 0;


public:
    constexpr DrawIndexedIndirectArguments& setIndexCount(u32 value)noexcept{ indexCount = value; return *this; }

    constexpr DrawIndexedIndirectArguments& setInstanceCount(u32 value)noexcept{ instanceCount = value; return *this; }

    constexpr DrawIndexedIndirectArguments& setStartIndexLocation(u32 value)noexcept{ startIndexLocation = value; return *this; }

    constexpr DrawIndexedIndirectArguments& setStartInstanceLocation(u32 value)noexcept{ startInstanceLocation = value; return *this; }
};

struct ComputeState{
    ComputePipeline* pipeline = nullptr;

    Buffer* indirectParams = nullptr;


public:
    constexpr ComputeState& setPipeline(ComputePipeline* value)noexcept{ pipeline = value; return *this; }
    constexpr ComputeState& setPipeline(ComputePipeline& value)noexcept{ pipeline = &value; return *this; }

    constexpr ComputeState& setIndirectParams(Buffer* value)noexcept{ indirectParams = value; return *this; }
    constexpr ComputeState& setIndirectParams(Buffer& value)noexcept{ indirectParams = &value; return *this; }
};

struct DispatchIndirectArguments{
    u32 groupsX = 1;
    u32 groupsY = 1;
    u32 groupsZ = 1;
};

struct DispatchMeshIndirectArguments{
    u32 groupsX = 1;
    u32 groupsY = 1;
    u32 groupsZ = 1;
};

struct MeshletState{
    MeshletPipeline* pipeline = nullptr;
    Framebuffer* framebuffer = nullptr;
    ViewportState viewport;
    Color blendConstantColor{};
    Buffer* indirectParams = nullptr;
    u8 dynamicStencilRefValue = 0;


public:
    constexpr MeshletState& setPipeline(MeshletPipeline* value)noexcept{ pipeline = value; return *this; }
    constexpr MeshletState& setPipeline(MeshletPipeline& value)noexcept{ pipeline = &value; return *this; }

    constexpr MeshletState& setFramebuffer(Framebuffer* value)noexcept{ framebuffer = value; return *this; }
    constexpr MeshletState& setFramebuffer(Framebuffer& value)noexcept{ framebuffer = &value; return *this; }

    constexpr MeshletState& setViewport(const ViewportState& value)noexcept{ viewport = value; return *this; }

    constexpr MeshletState& setBlendConstantColor(const Color& value)noexcept{ blendConstantColor = value; return *this; }

    constexpr MeshletState& setIndirectParams(Buffer* value)noexcept{ indirectParams = value; return *this; }
    constexpr MeshletState& setIndirectParams(Buffer& value)noexcept{ indirectParams = &value; return *this; }

    constexpr MeshletState& setDynamicStencilRefValue(u8 value)noexcept{ dynamicStencilRefValue = value; return *this; }
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


typedef GraphicsBackend::Handle<RayTracingShaderTable> RayTracingShaderTableHandle;

struct RayTracingState{
    RayTracingShaderTable* shaderTable = nullptr;
    Buffer* indirectParams = nullptr;


public:
    constexpr RayTracingState& setShaderTable(RayTracingShaderTable* value)noexcept{ shaderTable = value; return *this; }
    constexpr RayTracingState& setShaderTable(RayTracingShaderTable& value)noexcept{ shaderTable = &value; return *this; }

    constexpr RayTracingState& setIndirectParams(Buffer* value)noexcept{ indirectParams = value; return *this; }
    constexpr RayTracingState& setIndirectParams(Buffer& value)noexcept{ indirectParams = &value; return *this; }
};

struct RayTracingDispatchRaysIndirectArguments{
    u32 width = 1u;
    u32 height = 1u;
    u32 depth = 1u;


public:
    constexpr RayTracingDispatchRaysIndirectArguments& setWidth(u32 value)noexcept{ width = value; return *this; }

    constexpr RayTracingDispatchRaysIndirectArguments& setHeight(u32 value)noexcept{ height = value; return *this; }

    constexpr RayTracingDispatchRaysIndirectArguments& setDepth(u32 value)noexcept{ depth = value; return *this; }

    constexpr RayTracingDispatchRaysIndirectArguments& setDimensions(u32 w, u32 h = 1u, u32 d = 1u)noexcept{ width = w; height = h; depth = d; return *this; }
};

struct RayTracingDispatchRaysArguments{
    u32 width = 1;
    u32 height = 1;
    u32 depth = 1;


public:
    constexpr RayTracingDispatchRaysArguments& setWidth(u32 value)noexcept{ width = value; return *this; }

    constexpr RayTracingDispatchRaysArguments& setHeight(u32 value)noexcept{ height = value; return *this; }

    constexpr RayTracingDispatchRaysArguments& setDepth(u32 value)noexcept{ depth = value; return *this; }

    constexpr RayTracingDispatchRaysArguments& setDimensions(u32 w, u32 h = 1, u32 d = 1)noexcept{ width = w; height = h; depth = d; return *this; }
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

