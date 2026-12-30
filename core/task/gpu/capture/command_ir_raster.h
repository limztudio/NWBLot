// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "command_ir.h"

#include <global/arena_object.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma pack(push, 1)
inline constexpr usize s_GpuCommandIrGraphicsStateRecordBytes = 112u;
inline constexpr usize s_GpuCommandIrDrawRecordBytes = 36u;
struct GpuCommandIrRasterVertexWire{
    u32 resourceIndex = Limit<u32>::s_Max;
    u32 slot = 0u;
    u64 offset = 0u;
};

struct GpuCommandIrSetGraphicsStateRecord{
    GpuCommandIrHeader header;
    GpuCommandIrRecordContext context;
    u32 pipelineIndex = Limit<u32>::s_Max;
    u32 colorAttachmentIndex = Limit<u32>::s_Max;
    u32 framebufferOwnerIndex = Limit<u32>::s_Max;
    u32 indexResourceIndex = Limit<u32>::s_Max;
    u32 indexOffset = 0u;
    u64 blobOffsetBytes = 0u;
    u64 blobSizeBytes = 0u;
    GpuCommandIrFloatColor blendConstantColor;
    f32 viewportMinX = 0.f;
    f32 viewportMaxX = 0.f;
    f32 viewportMinY = 0.f;
    f32 viewportMaxY = 0.f;
    f32 viewportMinZ = 0.f;
    f32 viewportMaxZ = 0.f;
    GpuCommandIrRect scissor;
    u8 vertexBindingCount = 0u;
    u8 hasScissor = 0u;
    u8 indexFormat = Format::UNKNOWN;
    u8 stencilRef = 0u;
};

struct GpuCommandIrBindGraphicsHeapRecord{
    GpuCommandIrHeader header;
    GpuCommandIrRecordContext context;
    u32 pipelineIndex = Limit<u32>::s_Max;
    u32 heapOwnerIndex = Limit<u32>::s_Max;
};

struct GpuCommandIrSetPushConstantsRecord{
    GpuCommandIrHeader header;
    GpuCommandIrRecordContext context;
    u64 blobOffsetBytes = 0u;
    u64 blobSizeBytes = 0u;
};

struct GpuCommandIrDrawRecord{
    GpuCommandIrHeader header;
    GpuCommandIrRecordContext context;
    u32 vertexCount = 0u;
    u32 instanceCount = 0u;
    u32 startIndexLocation = 0u;
    u32 startVertexLocation = 0u;
    u32 startInstanceLocation = 0u;
};

struct GpuCommandIrEndRenderPassRecord{
    GpuCommandIrHeader header;
    GpuCommandIrRecordContext context;
};

struct GpuCommandIrSetComputeStateRecord{
    GpuCommandIrHeader header;
    GpuCommandIrRecordContext context;
    u32 pipelineIndex = Limit<u32>::s_Max;
    u32 indirectResourceIndex = Limit<u32>::s_Max;
    u32 stateOwnerIndex = Limit<u32>::s_Max;
    u32 reserved = 0u;
};

struct GpuCommandIrBindComputeHeapRecord{
    GpuCommandIrHeader header;
    GpuCommandIrRecordContext context;
    u32 pipelineIndex = Limit<u32>::s_Max;
    u32 heapOwnerIndex = Limit<u32>::s_Max;
    u32 accelStructCount = 0u;
    u32 accelStructHash = 0u;
};

struct GpuCommandIrDispatchRecord{
    GpuCommandIrHeader header;
    GpuCommandIrRecordContext context;
    u32 groupsX = 0u;
    u32 groupsY = 0u;
    u32 groupsZ = 0u;
    u32 reserved = 0u;
};

struct GpuCommandIrDispatchIndirectRecord{
    GpuCommandIrHeader header;
    GpuCommandIrRecordContext context;
    u32 offsetBytes = 0u;
    u32 reserved = 0u;
};
#pragma pack(pop)

static_assert(sizeof(GpuCommandIrRasterVertexWire) == 16u);
static_assert(sizeof(GpuCommandIrSetGraphicsStateRecord) == s_GpuCommandIrGraphicsStateRecordBytes);
static_assert(sizeof(GpuCommandIrBindGraphicsHeapRecord) == 24u);
static_assert(sizeof(GpuCommandIrSetPushConstantsRecord) == 32u);
static_assert(sizeof(GpuCommandIrDrawRecord) == s_GpuCommandIrDrawRecordBytes);
static_assert(sizeof(GpuCommandIrEndRenderPassRecord) == 16u);
static_assert(sizeof(GpuCommandIrSetComputeStateRecord) == 32u);
static_assert(sizeof(GpuCommandIrBindComputeHeapRecord) == 32u);
static_assert(sizeof(GpuCommandIrDispatchRecord) == 32u);
static_assert(sizeof(GpuCommandIrDispatchIndirectRecord) == 24u);
static_assert(IsStandardLayout_V<GpuCommandIrSetGraphicsStateRecord> && IsTriviallyCopyable_V<GpuCommandIrSetGraphicsStateRecord>);
static_assert(IsStandardLayout_V<GpuCommandIrSetComputeStateRecord> && IsTriviallyCopyable_V<GpuCommandIrSetComputeStateRecord>);
static_assert(IsStandardLayout_V<GpuCommandIrBindComputeHeapRecord> && IsTriviallyCopyable_V<GpuCommandIrBindComputeHeapRecord>);
static_assert(IsStandardLayout_V<GpuCommandIrDispatchRecord> && IsTriviallyCopyable_V<GpuCommandIrDispatchRecord>);
static_assert(IsStandardLayout_V<GpuCommandIrDispatchIndirectRecord> && IsTriviallyCopyable_V<GpuCommandIrDispatchIndirectRecord>);


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct GpuCommandIrRasterVertexBinding{
    GpuGraphResourceId resource;
    u32 slot = 0u;
    u64 offset = 0u;
};

struct GpuCommandIrRasterVertexOwner{
    GpuGraphResourceId resource;
    BufferHandle buffer;
    u32 slot = 0u;
    u64 offset = 0u;
};

struct GpuCommandIrRasterStateDesc{
    GpuGraphPipelineId pipeline;
    GraphicsPipelineHandle pipelineOwner;
    GpuGraphResourceId colorAttachment;
    FramebufferHandle framebufferOwner;
    Viewport viewport;
    Rect scissor;
    Color blendConstantColor;
    FixedVector<GpuCommandIrRasterVertexOwner, s_MaxVertexAttributes> vertexBuffers;
    GpuGraphResourceId indexResource;
    BufferHandle indexBuffer;
    u32 indexOffset = 0u;
    Format::Enum indexFormat = Format::UNKNOWN;
    b8 hasScissor = false;
    u8 dynamicStencilRefValue = 0u;
};

struct GpuCommandIrRasterTaskRecord{
    GpuTaskId task;
    GpuSubmissionPacketId packet;
    GpuGraphPipelineId pipeline;
    GpuGraphResourceId colorAttachment;
    GpuGraphResourceId indexResource;
    Viewport viewport;
    Rect scissor;
    Color blendConstantColor;
    FixedVector<GpuCommandIrRasterVertexBinding, s_MaxVertexAttributes> vertexBuffers;
    DrawArguments drawArguments;
    GpuPhysicalQueueId queue;
    u64 blobOffsetBytes = 0u;
    u64 blobSizeBytes = 0u;
    u32 framebufferOwnerIndex = Limit<u32>::s_Max;
    u32 heapOwnerIndex = Limit<u32>::s_Max;
    u32 indexOffset = 0u;
    Format::Enum indexFormat = Format::UNKNOWN;
    GpuCommandIrWireOpcode::Enum opcode = GpuCommandIrWireOpcode::SetGraphicsState;
    b8 hasScissor = false;
    u8 dynamicStencilRefValue = 0u;
};

struct GpuCommandIrComputeStateDesc{
    GpuGraphPipelineId pipeline;
    ComputePipelineHandle pipelineOwner;
    GpuGraphResourceId indirectResource;
    BufferHandle indirectBuffer;
};

struct GpuCommandIrComputeTaskRecord{
    GpuTaskId task;
    GpuSubmissionPacketId packet;
    GpuGraphPipelineId pipeline;
    GpuGraphResourceId indirectResource;
    GpuPhysicalQueueId queue;
    u32 stateOwnerIndex = Limit<u32>::s_Max;
    u32 heapOwnerIndex = Limit<u32>::s_Max;
    u32 accelStructCount = 0u;
    u32 accelStructHash = 0u;
    u32 groupsX = 0u;
    u32 groupsY = 0u;
    u32 groupsZ = 0u;
    u32 indirectOffsetBytes = 0u;
    GpuCommandIrWireOpcode::Enum opcode = GpuCommandIrWireOpcode::SetComputeState;
};

struct GpuCommandIrDecodedRecord{
    GpuCommandIrWireOpcode::Enum opcode = GpuCommandIrWireOpcode::CopyBuffer;
    union{
        GpuCommandIrBuiltinTaskRecord builtin{};
        GpuCommandIrRasterTaskRecord raster;
        GpuCommandIrComputeTaskRecord compute;
    };
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


interface IGpuCommandIrRetainedOwner{
    virtual ~IGpuCommandIrRetainedOwner()noexcept = default;


public:
    virtual void retain()noexcept = 0;
    virtual void release()noexcept = 0;
};

class GpuCommandIrOwnerAnchor final{
public:
    GpuCommandIrOwnerAnchor()noexcept = default;
    GpuCommandIrOwnerAnchor(IGpuCommandIrRetainedOwner* owner, AdoptRefT)noexcept;
    GpuCommandIrOwnerAnchor(const GpuCommandIrOwnerAnchor& other)noexcept;
    GpuCommandIrOwnerAnchor(GpuCommandIrOwnerAnchor&& other)noexcept;
    ~GpuCommandIrOwnerAnchor()noexcept;


public:
    GpuCommandIrOwnerAnchor& operator=(const GpuCommandIrOwnerAnchor& other)noexcept;
    GpuCommandIrOwnerAnchor& operator=(GpuCommandIrOwnerAnchor&& other)noexcept;


public:
    [[nodiscard]] b8 valid()const noexcept{ return m_owner != nullptr; }


private:
    IGpuCommandIrRetainedOwner* m_owner = nullptr;
};

template<typename T>
class GpuCommandIrRetainedOwnerBox final : public IGpuCommandIrRetainedOwner{
public:
    GpuCommandIrRetainedOwnerBox(GraphicsArena& arena, T owner)noexcept(IsNothrowMoveConstructible_V<T> && IsNothrowDestructible_V<T>)
        : m_arena(arena)
        , m_owner(Move(owner))
    {}
    virtual ~GpuCommandIrRetainedOwnerBox()noexcept override = default;


public:
    template<typename FactoryFn>
        requires (!IsSame_V<RemoveCVRef_T<FactoryFn>, T> && requires(FactoryFn&& factory){ requires IsSame_V<decltype(Forward<FactoryFn>(factory)()), T>; })
    GpuCommandIrRetainedOwnerBox(GraphicsArena& arena, FactoryFn&& factory)noexcept(noexcept(Forward<FactoryFn>(factory)()) && IsNothrowDestructible_V<T>)
        : m_arena(arena)
        , m_owner(Forward<FactoryFn>(factory)())
    {}


public:
    virtual void retain()noexcept override{ m_references.fetch_add(1u, MemoryOrder::relaxed); }

    virtual void release()noexcept override{
        if(m_references.fetch_sub(1u, MemoryOrder::release) == 1u){
            AtomicThreadFence(MemoryOrder::acquire);
            DestroyArenaObjectNoexcept(m_arena, this);
        }
    }

    [[nodiscard]] const T& value()const noexcept{ return m_owner; }


private:
    GraphicsArena& m_arena;
    T m_owner;
    Atomic<u32> m_references{ 1u };
};

template<typename T>
[[nodiscard]] Expected<GpuCommandIrOwnerAnchor> MakeGpuCommandIrOwnerAnchor(GraphicsArena& arena, T owner)noexcept(IsNothrowConvertible_V<T&&, T> && IsNothrowMoveConstructible_V<T> && IsNothrowDestructible_V<T>){
    auto* const box = NewArenaObject<GpuCommandIrRetainedOwnerBox<T>>(arena, arena, Move(owner));
    if(!box)
        return MakeUnexpected(Failure{});
    return GpuCommandIrOwnerAnchor(box, s_AdoptRef);
}

template<typename T, typename Factory>
[[nodiscard]] Expected<GpuCommandIrOwnerAnchor> MakeGpuCommandIrOwnerFrom(GraphicsArena& arena, Factory&& factory){
    auto* const box = NewArenaObject<GpuCommandIrRetainedOwnerBox<T>>(arena, arena, Forward<Factory>(factory));
    if(!box)
        return MakeUnexpected(Failure{});
    return GpuCommandIrOwnerAnchor(box, s_AdoptRef);
}

template<typename T>
[[nodiscard]] Expected<GpuCommandIrOwnerAnchor> RetainGpuCommandIrOwner(GpuCommandIrCapture& capture, const T& owner){
    return MakeGpuCommandIrOwnerAnchor(capture.ownerArena(), owner);
}

struct GpuCommandIrRasterStateOwner{
    GraphicsPipelineHandle pipeline;
    FramebufferHandle framebuffer;
    FixedVector<BufferHandle, s_MaxVertexAttributes> vertexBuffers;
    BufferHandle indexBuffer;
    GpuGraphResourceId colorAttachment;
    usize recordIndex = 0u;
};

struct GpuCommandIrRasterHeapOwner{
    GraphicsPipelineHandle pipeline;
    GpuCommandIrOwnerAnchor lease;
    GpuCommandIrOwnerAnchor descriptors;
    GpuDescriptorHeap* heap = nullptr;
    usize recordIndex = 0u;
};

struct GpuCommandIrComputeStateOwner{
    ComputePipelineHandle pipeline;
    BufferHandle indirectBuffer;
    GpuGraphResourceId indirectResource;
    usize recordIndex = 0u;
};

struct GpuCommandIrComputeHeapOwner{
    ComputePipelineHandle pipeline;
    GpuCommandIrOwnerAnchor lease;
    GpuCommandIrOwnerAnchor descriptors;
    GpuDescriptorHeap* heap = nullptr;
    Array<GpuDescriptorHandle, s_MaxBoundAccelStructHandles> accelStructHandles{};
    u32 accelStructCount = 0u;
    usize recordIndex = 0u;
};

struct GpuCommandIrOwnerTable{
    GraphicsVector<GpuCommandIrRasterStateOwner> stateOwners;
    GraphicsVector<GpuCommandIrRasterHeapOwner> heapOwners;
    GraphicsVector<GpuCommandIrComputeStateOwner> computeStateOwners;
    GraphicsVector<GpuCommandIrComputeHeapOwner> computeHeapOwners;
    GpuDescriptorHeap* cachedLeaseHeap = nullptr;
    GraphicsArena* cachedLeaseArena = nullptr;
    GpuCommandIrOwnerAnchor cachedLease;


public:
    explicit GpuCommandIrOwnerTable(GraphicsArena& arena)noexcept
        : stateOwners(arena)
        , heapOwners(arena)
        , computeStateOwners(arena)
        , computeHeapOwners(arena)
    {}
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

