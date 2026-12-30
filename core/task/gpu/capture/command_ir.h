// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <core/task/gpu/compiler/compiled_graph.h>

#include <global/binary.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace GpuCommandIrOpcode{
    static constexpr u8 s_GpuCommandIrOpcodeCopyBufferBase = 0u;
    enum Enum : u8{
        CopyBuffer = s_GpuCommandIrOpcodeCopyBufferBase,
        CopyTexture,
        ClearBuffer,
        ClearTexture,
        ClearTextureRectUInt,
        UploadBuffer,
        UploadTexture,

        kCount,
    };
};

namespace GpuCommandIrWireOpcode{
    static constexpr auto s_GpuCommandIrWireOpcodeSetGraphicsStateBase = 0u;
    enum Enum : u16{
        SetGraphicsState = s_GpuCommandIrWireOpcodeSetGraphicsStateBase,
        Draw,
        DrawIndexed,
        SetComputeState,
        Dispatch,
        DispatchIndirect,
        CopyBuffer,
        CopyTexture,
        ClearBuffer,
        ClearTexture,
        ClearTextureRectUInt,
        UploadBuffer,
        UploadTexture,
        BindGraphicsHeap,
        SetPushConstants,
        EndRenderPass,
        BindComputeHeap,

        kCount,
    };
};

inline constexpr u32 s_GpuCommandIrStreamMagic = 0x4E574349u;
inline constexpr u16 s_GpuCommandIrStreamVersion = 6u;

#pragma pack(push, 1)
struct GpuCommandIrStreamHeaderPrefix{
    u32 magic = s_GpuCommandIrStreamMagic;
    u16 version = s_GpuCommandIrStreamVersion;
    u16 reserved = 0u;
};

struct GpuCommandIrStreamHeader{
    u32 magic = s_GpuCommandIrStreamMagic;
    u16 version = s_GpuCommandIrStreamVersion;
    u16 reserved = 0u;
    u64 graphGeneration = 0u;
    u64 planGeneration = 0u;
    u64 recordCount = 0u;
    u64 commandBytes = 0u;
    u64 blobBytes = 0u;
};

struct GpuCommandIrHeader{
    GpuCommandIrWireOpcode::Enum opcode = GpuCommandIrWireOpcode::CopyBuffer;
    u16 byteSize = 0u;
};

struct GpuCommandIrRecordContext{
    u32 taskIndex = Limit<u32>::s_Max;
    u32 packetIndex = Limit<u32>::s_Max;
    u16 queueIndex = Limit<u16>::s_Max;
    u16 queueDeviceGeneration = 0u;
};

struct GpuCommandIrTextureSlice{
    u32 x = 0u;
    u32 y = 0u;
    u32 z = 0u;
    u32 width = TextureSlice::s_AllDimensions;
    u32 height = TextureSlice::s_AllDimensions;
    u32 depth = TextureSlice::s_AllDimensions;
    u32 mipLevel = 0u;
    u32 arraySlice = 0u;
};

struct GpuCommandIrTextureSubresourceSet{
    u32 baseMipLevel = 0u;
    u32 numMipLevels = 1u;
    u32 baseArraySlice = 0u;
    u32 numArraySlices = 1u;
};

struct GpuCommandIrRect{
    i32 minX = 0;
    i32 maxX = 0;
    i32 minY = 0;
    i32 maxY = 0;
};

struct GpuCommandIrFloatColor{
    f32 r = 0.f;
    f32 g = 0.f;
    f32 b = 0.f;
    f32 a = 0.f;
};

struct GpuCommandIrUIntColor{
    u32 r = 0u;
    u32 g = 0u;
    u32 b = 0u;
    u32 a = 0u;
};

struct GpuCommandIrIntColor{
    i32 r = 0;
    i32 g = 0;
    i32 b = 0;
    i32 a = 0;
};

struct GpuCommandIrCopyBufferRecord{
    GpuCommandIrHeader header;
    GpuCommandIrRecordContext context;
    u32 sourceResourceIndex = Limit<u32>::s_Max;
    u32 destinationResourceIndex = Limit<u32>::s_Max;
    u64 sourceOffsetBytes = 0u;
    u64 destinationOffsetBytes = 0u;
    u64 dataSizeBytes = 0u;
};

struct GpuCommandIrCopyTextureRecord{
    GpuCommandIrHeader header;
    GpuCommandIrRecordContext context;
    u32 sourceResourceIndex = Limit<u32>::s_Max;
    u32 destinationResourceIndex = Limit<u32>::s_Max;
    GpuCommandIrTextureSlice sourceSlice;
    GpuCommandIrTextureSlice destinationSlice;
};

struct GpuCommandIrClearBufferRecord{
    GpuCommandIrHeader header;
    GpuCommandIrRecordContext context;
    u32 destinationResourceIndex = Limit<u32>::s_Max;
    u32 clearValue = 0u;
};

namespace GpuCommandIrClearTextureFlag{
    static constexpr u8 s_GpuCommandIrClearTextureFlagNoneBase = 0u;
    enum Mask : u8{
        None = s_GpuCommandIrClearTextureFlagNoneBase,
        ClearDepth = 1u << 0u,
        ClearStencil = 1u << 1u,
    };
};

struct GpuCommandIrClearTextureRecord{
    GpuCommandIrHeader header;
    GpuCommandIrRecordContext context;
    u32 destinationResourceIndex = Limit<u32>::s_Max;
    GpuCommandIrTextureSubresourceSet destinationSubresources;
    GpuCommandIrFloatColor floatClearValue;
    GpuCommandIrUIntColor uintClearValue;
    GpuCommandIrIntColor intClearValue;
    f32 depthClearValue = 1.f;
    u8 stencilClearValue = 0u;
    u8 clearTextureValueType = GpuClearTextureTaskValueType::UInt;
    GpuCommandIrClearTextureFlag::Mask clearFlags = GpuCommandIrClearTextureFlag::None;
    u8 reserved = 0u;
};

struct GpuCommandIrClearTextureRectUIntRecord{
    GpuCommandIrHeader header;
    GpuCommandIrRecordContext context;
    u32 destinationResourceIndex = Limit<u32>::s_Max;
    GpuCommandIrTextureSubresourceSet destinationSubresources;
    GpuCommandIrRect clearRect;
    GpuCommandIrUIntColor uintClearValue;
};

struct GpuCommandIrUploadBufferRecord{
    GpuCommandIrHeader header;
    GpuCommandIrRecordContext context;
    u32 sourceUploadBlobIndex = Limit<u32>::s_Max;
    u32 destinationResourceIndex = Limit<u32>::s_Max;
    u64 blobOffsetBytes = 0u;
    u64 blobSizeBytes = 0u;
    u64 destinationOffsetBytes = 0u;
    u32 finalState = ResourceStates::Unknown;
    u32 reserved = 0u;
};

struct GpuCommandIrUploadTextureRecord{
    GpuCommandIrHeader header;
    GpuCommandIrRecordContext context;
    u32 sourceUploadBlobIndex = Limit<u32>::s_Max;
    u32 destinationResourceIndex = Limit<u32>::s_Max;
    u64 blobOffsetBytes = 0u;
    u64 blobSizeBytes = 0u;
    GpuCommandIrTextureSlice destinationSlice;
    u64 rowPitch = 0u;
    u64 depthPitch = 0u;
    u32 finalState = ResourceStates::Unknown;
    u8 aspect = TextureUploadAspect::Automatic;
    u8 reserved0 = 0u;
    u16 reserved1 = 0u;
};
#pragma pack(pop)

static constexpr usize s_GpuCommandIrStreamHeaderPrefixByteSize = 8u;
static_assert(sizeof(GpuCommandIrStreamHeaderPrefix) == s_GpuCommandIrStreamHeaderPrefixByteSize, "Command IR stream header prefix wire layout drifted");
static constexpr usize s_GpuCommandIrStreamHeaderByteSize = 48u;
static_assert(sizeof(GpuCommandIrStreamHeader) == s_GpuCommandIrStreamHeaderByteSize, "Command IR stream header wire layout drifted");
static constexpr usize s_GpuCommandIrHeaderByteSize = 4u;
static_assert(sizeof(GpuCommandIrHeader) == s_GpuCommandIrHeaderByteSize, "Command IR command header wire layout drifted");
static constexpr usize s_GpuCommandIrRecordContextByteSize = 12u;
static_assert(sizeof(GpuCommandIrRecordContext) == s_GpuCommandIrRecordContextByteSize, "Command IR context wire layout drifted");
static constexpr usize s_GpuCommandIrTextureSliceByteSize = 32u;
static_assert(sizeof(GpuCommandIrTextureSlice) == s_GpuCommandIrTextureSliceByteSize, "Command IR texture slice wire layout drifted");
static constexpr usize s_GpuCommandIrTextureSubresourceSetByteSize = 16u;
static_assert(sizeof(GpuCommandIrTextureSubresourceSet) == s_GpuCommandIrTextureSubresourceSetByteSize, "Command IR subresource wire layout drifted");
static constexpr usize s_GpuCommandIrRectByteSize = 16u;
static_assert(sizeof(GpuCommandIrRect) == s_GpuCommandIrRectByteSize, "Command IR rect wire layout drifted");
static constexpr usize s_GpuCommandIrCopyBufferRecordByteSize = 48u;
static_assert(sizeof(GpuCommandIrCopyBufferRecord) == s_GpuCommandIrCopyBufferRecordByteSize, "Command IR copy-buffer wire layout drifted");
static constexpr usize s_GpuCommandIrCopyTextureRecordByteSize = 88u;
static_assert(sizeof(GpuCommandIrCopyTextureRecord) == s_GpuCommandIrCopyTextureRecordByteSize, "Command IR copy-texture wire layout drifted");
static constexpr usize s_GpuCommandIrClearBufferRecordByteSize = 24u;
static_assert(sizeof(GpuCommandIrClearBufferRecord) == s_GpuCommandIrClearBufferRecordByteSize, "Command IR clear-buffer wire layout drifted");
static constexpr usize s_GpuCommandIrClearTextureRecordByteSize = 92u;
static_assert(sizeof(GpuCommandIrClearTextureRecord) == s_GpuCommandIrClearTextureRecordByteSize, "Command IR clear-texture wire layout drifted");
static constexpr usize s_GpuCommandIrClearTextureRectUIntRecordByteSize = 68u;
static_assert(sizeof(GpuCommandIrClearTextureRectUIntRecord) == s_GpuCommandIrClearTextureRectUIntRecordByteSize, "Command IR rectangular clear wire layout drifted");
static constexpr usize s_GpuCommandIrUploadBufferRecordByteSize = 56u;
static_assert(sizeof(GpuCommandIrUploadBufferRecord) == s_GpuCommandIrUploadBufferRecordByteSize, "Command IR upload-buffer wire layout drifted");
static constexpr usize s_GpuCommandIrUploadTextureRecordByteSize = 96u;
static_assert(sizeof(GpuCommandIrUploadTextureRecord) == s_GpuCommandIrUploadTextureRecordByteSize, "Command IR upload-texture wire layout drifted");
static constexpr usize s_CommandIrPackedAlignBytes = 1u;
static_assert(alignof(GpuCommandIrStreamHeader) == s_CommandIrPackedAlignBytes, "Command IR stream header must stay packed");
static_assert(alignof(GpuCommandIrCopyBufferRecord) == s_CommandIrPackedAlignBytes, "Command IR records must stay packed");
static_assert(IsStandardLayout_V<GpuCommandIrStreamHeader>, "Command IR stream header must be binary-serializable");
static_assert(IsTriviallyCopyable_V<GpuCommandIrStreamHeader>, "Command IR stream header must be binary-serializable");
static_assert(IsStandardLayout_V<GpuCommandIrCopyBufferRecord>, "Command IR records must be binary-serializable");
static_assert(IsTriviallyCopyable_V<GpuCommandIrCopyBufferRecord>, "Command IR records must be binary-serializable");
static_assert(IsStandardLayout_V<GpuCommandIrCopyTextureRecord>, "Command IR records must be binary-serializable");
static_assert(IsTriviallyCopyable_V<GpuCommandIrCopyTextureRecord>, "Command IR records must be binary-serializable");
static_assert(IsStandardLayout_V<GpuCommandIrClearBufferRecord>, "Command IR records must be binary-serializable");
static_assert(IsTriviallyCopyable_V<GpuCommandIrClearBufferRecord>, "Command IR records must be binary-serializable");
static_assert(IsStandardLayout_V<GpuCommandIrClearTextureRecord>, "Command IR records must be binary-serializable");
static_assert(IsTriviallyCopyable_V<GpuCommandIrClearTextureRecord>, "Command IR records must be binary-serializable");
static_assert(IsStandardLayout_V<GpuCommandIrClearTextureRectUIntRecord>, "Command IR records must be binary-serializable");
static_assert(IsTriviallyCopyable_V<GpuCommandIrClearTextureRectUIntRecord>, "Command IR records must be binary-serializable");
static_assert(IsStandardLayout_V<GpuCommandIrUploadBufferRecord> && IsTriviallyCopyable_V<GpuCommandIrUploadBufferRecord>);
static_assert(IsStandardLayout_V<GpuCommandIrUploadTextureRecord> && IsTriviallyCopyable_V<GpuCommandIrUploadTextureRecord>);


struct GpuCommandIrBuiltinTaskRecord{
    GpuTaskId task;
    GpuSubmissionPacketId packet;
    GpuGraphResourceId source;
    GpuGraphResourceId destination;
    GpuUploadBlobId sourceUploadBlob;
    u64 sourceOffsetBytes = 0u;
    u64 destinationOffsetBytes = 0u;
    u64 dataSizeBytes = 0u;
    u64 blobOffsetBytes = 0u;
    u64 blobSizeBytes = 0u;
    u64 rowPitch = 0u;
    u64 depthPitch = 0u;
    TextureSlice sourceSlice;
    TextureSlice destinationSlice;
    TextureSubresourceSet destinationSubresources = s_AllSubresources;
    Rect clearRect;
    Color floatClearValue;
    UIntColor uintClearValue;
    IntColor intClearValue;
    GpuPhysicalQueueId queue;
    f32 depthClearValue = 1.f;
    GpuCommandIrOpcode::Enum opcode = GpuCommandIrOpcode::CopyBuffer;
    GpuClearTextureTaskValueType::Enum clearTextureValueType = GpuClearTextureTaskValueType::UInt;
    TextureUploadAspect::Enum uploadAspect = TextureUploadAspect::Automatic;
    ResourceStates::Mask finalState = ResourceStates::Unknown;
    u8 stencilClearValue = 0u;
    b8 clearDepth = false;
    b8 clearStencil = false;
};

struct GpuCommandIrDecodedRecord;
struct GpuCommandIrRasterStateDesc;
struct GpuCommandIrRasterStateOwner;
struct GpuCommandIrRasterHeapOwner;
struct GpuCommandIrComputeStateDesc;
struct GpuCommandIrComputeStateOwner;
struct GpuCommandIrComputeHeapOwner;
struct GpuCommandIrOwnerTable;
class GpuCommandIrOwnerAnchor;

namespace GpuCommandIrStreamReadStatus{
    enum Enum : u8{
        End,
        Error,
    };
};

namespace GpuCommandIrStreamValidationError{
    enum Enum : u8{
        None,
        NullData,
        TruncatedStreamHeader,
        InvalidMagic,
        UnsupportedVersion,
        InvalidHeaderReserved,
        PayloadSizeMismatch,
        InvalidGraphGeneration,
        InvalidPlanGeneration,
        InvalidRecordCount,
        TruncatedRecord,
        InvalidRecordSize,
        UnsupportedOpcode,
        InvalidRecord,
        TrailingPayload,
        InvalidBlobRange,
    };
};

struct GpuCommandIrStreamValidationResult{
    usize byteOffset = 0u;
    u64 recordIndex = Limit<u64>::s_Max;
    GpuCommandIrStreamValidationError::Enum error = GpuCommandIrStreamValidationError::None;
    b8 complete = false;


public:
    [[nodiscard]] constexpr b8 valid()const noexcept{
        return complete && error == GpuCommandIrStreamValidationError::None;
    }

    [[nodiscard]] constexpr b8 failed()const noexcept{
        return error != GpuCommandIrStreamValidationError::None;
    }
};

namespace GpuCommandIrDetail{

struct GpuCommandIrStreamCursorState{
    BinaryByteView commandBytes;
    BinaryByteView blobBytes;
    GpuCommandIrStreamValidationResult validation;
    usize cursor = 0u;
    usize payloadEnd = 0u;
    usize nextBlobOffset = 0u;
    u64 graphGeneration = 0u;
    u64 planGeneration = 0u;
    u64 recordCount = 0u;
    u64 nextRecordIndex = 0u;
};

};

class GpuCommandIrStreamReader final : NoCopy{
public:
    explicit GpuCommandIrStreamReader(BinaryByteView bytes)noexcept;
    GpuCommandIrStreamReader(BinaryByteView commandBytes, BinaryByteView blobBytes)noexcept;


public:
    [[nodiscard]] Expected<GpuCommandIrBuiltinTaskRecord, GpuCommandIrStreamReadStatus::Enum> nextBuiltinTask()noexcept;
    [[nodiscard]] Expected<GpuCommandIrDecodedRecord, GpuCommandIrStreamReadStatus::Enum> next()noexcept;
    [[nodiscard]] const GpuCommandIrStreamValidationResult& validation()const noexcept{ return m_state.validation; }

    [[nodiscard]] u64 graphGeneration()const noexcept{ return m_state.graphGeneration; }

    [[nodiscard]] u64 planGeneration()const noexcept{ return m_state.planGeneration; }

    [[nodiscard]] u64 recordCount()const noexcept{ return m_state.recordCount; }
    [[nodiscard]] BinaryByteView blobBytes()const noexcept;


private:
    void fail(GpuCommandIrStreamValidationError::Enum error, usize byteOffset, u64 recordIndex)noexcept;


private:
    GpuCommandIrDetail::GpuCommandIrStreamCursorState m_state;
};

[[nodiscard]] GpuCommandIrStreamValidationResult ValidateGpuCommandIrStream(BinaryByteView bytes)noexcept;


class GpuCommandIrCapture;

class GpuCommandIrCaptureCheckpoint final{
    friend class GpuCommandIrCapture;


public:
    GpuCommandIrCaptureCheckpoint()noexcept = default;


private:
    u64 m_ownerIdentity = 0u;
    u64 m_resetEpoch = 0u;
    u64 m_prefixSerial = 0u;
    u64 m_graphGeneration = 0u;
    u64 m_planGeneration = 0u;
    u64 m_recordingAttemptGeneration = 0u;
    usize m_recordCount = 0u;
    usize m_commandSize = 0u;
    usize m_blobSize = 0u;
    usize m_rasterStateOwnerCount = 0u;
    usize m_rasterHeapOwnerCount = 0u;
    usize m_computeStateOwnerCount = 0u;
    usize m_computeHeapOwnerCount = 0u;
};

class GpuCommandIrOwnedStream final : NoCopy{
    friend class GpuCommandIrCapture;


public:
    explicit GpuCommandIrOwnedStream(GraphicsArena& arena)noexcept
        : m_arena(arena)
        , m_bytes(arena)
    {}
    GpuCommandIrOwnedStream(GpuCommandIrOwnedStream&& other)noexcept
        : m_arena(other.m_arena)
        , m_bytes(Move(other.m_bytes))
        , m_owners(Exchange(other.m_owners, nullptr))
    {}
    ~GpuCommandIrOwnedStream()noexcept;


public:
    [[nodiscard]] BinaryByteView bytes()const noexcept{ return BinaryByteView{ m_bytes.data(), m_bytes.size() }; }
    [[nodiscard]] const GpuCommandIrRasterStateOwner* rasterStateOwner(u32 index)const noexcept;
    [[nodiscard]] const GpuCommandIrRasterHeapOwner* rasterHeapOwner(u32 index)const noexcept;
    [[nodiscard]] const GpuCommandIrComputeStateOwner* computeStateOwner(u32 index)const noexcept;
    [[nodiscard]] const GpuCommandIrComputeHeapOwner* computeHeapOwner(u32 index)const noexcept;
    [[nodiscard]] const GpuCommandIrOwnerTable* owners()const noexcept{ return m_owners; }


private:
    GraphicsArena& m_arena;
    GraphicsBytes m_bytes;
    GpuCommandIrOwnerTable* m_owners = nullptr;
};

namespace GpuCommandIrReplayError{
    enum Enum : u8{
        None,
        InvalidStream,
        InvalidCompiledGraph,
        InvalidPacket,
        PacketQueueUnavailable,
        MissingTransferCapability,
        GraphGenerationMismatch,
        PlanGenerationMismatch,
        RecordQueueMismatch,
        InvalidTask,
        CompiledTaskMismatch,
        TaskOrderMismatch,
        InvalidResource,
        ResourceUseMismatch,
        ResourceTypeMismatch,
        MissingBackendResource,
        InvalidBufferCopy,
        InvalidTextureCopy,
        InvalidBufferClear,
        InvalidTextureClear,
        CommandListNotRecording,
        CommandListRenderPassActive,
        CommandListQueueMismatch,
        StreamChangedDuringReplay,
        CommandListRecordingFailed,
        BackendResourceNotReady,
        PermanentResourceStateMismatch,
        InvalidBufferUpload,
        InvalidTextureUpload,
        MissingOwnedSidecar,
        MissingGraphicsCapability,
        InvalidRasterState,
        InvalidRasterDraw,
        InvalidRasterOwner,
        MissingComputeCapability,
        InvalidComputeState,
        InvalidComputeDispatch,
        InvalidComputeOwner,
    };
};

struct GpuCommandIrReplayResult{
    GpuCommandIrReplayError::Enum error = GpuCommandIrReplayError::None;
    GpuCommandIrStreamValidationResult streamValidation;
    u64 recordIndex = Limit<u64>::s_Max;


public:
    [[nodiscard]] constexpr b8 valid()const noexcept{
        return error == GpuCommandIrReplayError::None;
    }
};

[[nodiscard]] GpuCommandIrReplayResult PreflightGpuCommandIrPacket(BinaryByteView bytes, const GpuTaskGraphDeclarationReadView& graph, const GpuCompiledGraph::ReadView& compiledGraph, GpuSubmissionPacketId packet)noexcept;
[[nodiscard]] GpuCommandIrReplayResult PreflightGpuCommandIrPacket(const GpuCommandIrOwnedStream& stream, const GpuTaskGraphDeclarationReadView& graph, const GpuCompiledGraph::ReadView& compiledGraph, GpuSubmissionPacketId packet)noexcept;

[[nodiscard]] GpuCommandIrReplayResult ReplayGpuCommandIrPacket(const GpuCommandIrOwnedStream& stream, const GpuTaskGraphDeclarationReadView& graph, const GpuCompiledGraph::ReadView& compiledGraph, GpuSubmissionPacketId packet, CommandList& commandList);
[[nodiscard]] GpuCommandIrReplayResult ReplayGpuCommandIrPacket(const GpuCommandIrCapture& capture, const GpuTaskGraphDeclarationReadView& graph, const GpuCompiledGraph::ReadView& compiledGraph, GpuSubmissionPacketId packet, CommandList& commandList);


class GpuCommandIrCapture final : NoCopy{
public:
    explicit GpuCommandIrCapture(GraphicsArena& arena);
    explicit GpuCommandIrCapture(GraphicsAllocator& allocator)
        : GpuCommandIrCapture(allocator.getObjectArena())
    {}
    ~GpuCommandIrCapture()noexcept;


public:
    void reset()noexcept;

    [[nodiscard]] usize recordCount()const noexcept{ return m_recordEndOffsets.size(); }

    [[nodiscard]] u64 graphGeneration()const noexcept{ return m_graphGeneration; }

    [[nodiscard]] u64 planGeneration()const noexcept{ return m_planGeneration; }

    [[nodiscard]] u64 recordingAttemptGeneration()const noexcept{ return m_recordingAttemptGeneration; }
    [[nodiscard]] b8 beginRecordingAttempt(u64 recordingAttemptGeneration)noexcept;
    [[nodiscard]] BinaryByteView commandBytes()const;
    [[nodiscard]] BinaryByteView rawCommandBytes()const noexcept{ return BinaryByteView{ m_commandBytes.data(), m_commandBytes.size() }; }
    [[nodiscard]] BinaryByteView rawBlobBytes()const noexcept{ return BinaryByteView{ m_blobBytes.data(), m_blobBytes.size() }; }
    [[nodiscard]] const GpuCommandIrRasterStateOwner* rasterStateOwner(u32 index)const noexcept;
    [[nodiscard]] const GpuCommandIrRasterHeapOwner* rasterHeapOwner(u32 index)const noexcept;
    [[nodiscard]] const GpuCommandIrComputeStateOwner* computeStateOwner(u32 index)const noexcept;
    [[nodiscard]] const GpuCommandIrComputeHeapOwner* computeHeapOwner(u32 index)const noexcept;
    [[nodiscard]] const GpuCommandIrOwnerTable* owners()const noexcept{ return m_owners; }
    [[nodiscard]] Expected<GpuCommandIrOwnedStream> exportOwned(GraphicsArena& arena)const;
    [[nodiscard]] Expected<GpuCommandIrOwnedStream> exportOwned()const{ return exportOwned(m_arena); }
    [[nodiscard]] GraphicsArena& ownerArena()const noexcept{ return m_arena; }
    [[nodiscard]] GpuCommandIrCaptureCheckpoint checkpoint()const noexcept;
    [[nodiscard]] b8 rollback(const GpuCommandIrCaptureCheckpoint& target)noexcept;
    [[nodiscard]] b8 captureSetGraphicsState(GpuTaskId task, GpuSubmissionPacketId packet, GpuPhysicalQueueId queue, const GpuCommandIrRasterStateDesc& state);
    [[nodiscard]] b8 captureBindGraphicsHeap(
        GpuDescriptorHeap& heap,
        GraphicsArena& ownerArena,
        GpuTaskId task,
        GpuSubmissionPacketId packet,
        GpuPhysicalQueueId queue,
        GpuGraphPipelineId pipeline,
        const GraphicsPipelineHandle& pipelineOwner,
        const GpuCommandIrOwnerAnchor& descriptorOwner
    );
    [[nodiscard]] b8 captureBindGraphicsHeap(
        GpuDescriptorHeap& heap,
        GpuTaskId task,
        GpuSubmissionPacketId packet,
        GpuPhysicalQueueId queue,
        GpuGraphPipelineId pipeline,
        const GraphicsPipelineHandle& pipelineOwner,
        const GpuCommandIrOwnerAnchor& descriptorOwner
    ){
        return captureBindGraphicsHeap(heap, m_arena, task, packet, queue, pipeline, pipelineOwner, descriptorOwner);
    }
    [[nodiscard]] b8 captureSetComputeState(GpuTaskId task, GpuSubmissionPacketId packet, GpuPhysicalQueueId queue, const GpuCommandIrComputeStateDesc& state);
    [[nodiscard]] b8 captureBindComputeHeap(
        GpuDescriptorHeap& heap,
        GraphicsArena& ownerArena,
        GpuTaskId task,
        GpuSubmissionPacketId packet,
        GpuPhysicalQueueId queue,
        GpuGraphPipelineId pipeline,
        const ComputePipelineHandle& pipelineOwner,
        Span<const GpuDescriptorHandle> accelStructHandles,
        const GpuCommandIrOwnerAnchor& descriptorOwner
    );
    [[nodiscard]] b8 captureBindComputeHeap(
        GpuDescriptorHeap& heap,
        GraphicsArena& ownerArena,
        GpuTaskId task,
        GpuSubmissionPacketId packet,
        GpuPhysicalQueueId queue,
        GpuGraphPipelineId pipeline,
        const ComputePipelineHandle& pipelineOwner,
        Span<const GpuDescriptorHandle> accelStructHandles = {}
    );
    [[nodiscard]] b8 captureBindComputeHeap(
        GpuDescriptorHeap& heap,
        GpuTaskId task,
        GpuSubmissionPacketId packet,
        GpuPhysicalQueueId queue,
        GpuGraphPipelineId pipeline,
        const ComputePipelineHandle& pipelineOwner,
        Span<const GpuDescriptorHandle> accelStructHandles,
        const GpuCommandIrOwnerAnchor& descriptorOwner
    ){
        return captureBindComputeHeap(heap, m_arena, task, packet, queue, pipeline, pipelineOwner, accelStructHandles, descriptorOwner);
    }
    [[nodiscard]] b8 captureBindComputeHeap(
        GpuDescriptorHeap& heap,
        GpuTaskId task,
        GpuSubmissionPacketId packet,
        GpuPhysicalQueueId queue,
        GpuGraphPipelineId pipeline,
        const ComputePipelineHandle& pipelineOwner,
        Span<const GpuDescriptorHandle> accelStructHandles = {}
    ){
        return captureBindComputeHeap(heap, m_arena, task, packet, queue, pipeline, pipelineOwner, accelStructHandles);
    }
    [[nodiscard]] b8 captureDispatch(GpuTaskId task, GpuSubmissionPacketId packet, GpuPhysicalQueueId queue, u32 groupsX, u32 groupsY, u32 groupsZ);
    [[nodiscard]] b8 captureDispatchIndirect(GpuTaskId task, GpuSubmissionPacketId packet, GpuPhysicalQueueId queue, u32 offsetBytes);
    [[nodiscard]] b8 capturePushConstants(GpuTaskId task, GpuSubmissionPacketId packet, GpuPhysicalQueueId queue, BinaryByteView bytes);
    template<typename T>
        requires IsTriviallyCopyable_V<T>
    [[nodiscard]] b8 capturePushValue(GpuTaskId task, GpuSubmissionPacketId packet, GpuPhysicalQueueId queue, const T& value){
        return capturePushConstants(task, packet, queue, BinaryByteView{ reinterpret_cast<const u8*>(AddressOf(value)), sizeof(T) });
    }
    [[nodiscard]] b8 captureDraw(GpuTaskId task, GpuSubmissionPacketId packet, GpuPhysicalQueueId queue, const DrawArguments& arguments, b8 indexed);
    [[nodiscard]] b8 captureEndRenderPass(GpuTaskId task, GpuSubmissionPacketId packet, GpuPhysicalQueueId queue);

    [[nodiscard]] b8 captureUploadBuffer(
        GpuTaskId task,
        GpuSubmissionPacketId packet,
        GpuPhysicalQueueId queue,
        GpuUploadBlobId sourceBlob,
        GpuGraphResourceId destination,
        u64 destinationOffsetBytes,
        BinaryByteView sourceBytes,
        ResourceStates::Mask finalState
    );
    [[nodiscard]] b8 captureUploadTexture(
        GpuTaskId task,
        GpuSubmissionPacketId packet,
        GpuPhysicalQueueId queue,
        GpuUploadBlobId sourceBlob,
        GpuGraphResourceId destination,
        TextureSlice destinationSlice,
        usize rowPitch,
        usize depthPitch,
        TextureUploadAspect::Enum aspect,
        BinaryByteView sourceBytes,
        ResourceStates::Mask finalState
    );

    [[nodiscard]] b8 captureCopyBuffer(GpuTaskId task, GpuSubmissionPacketId packet, GpuPhysicalQueueId queue, GpuGraphResourceId source, u64 sourceOffsetBytes, GpuGraphResourceId destination, u64 destinationOffsetBytes, u64 dataSizeBytes);
    [[nodiscard]] b8 captureCopyTexture(GpuTaskId task, GpuSubmissionPacketId packet, GpuPhysicalQueueId queue, GpuGraphResourceId source, TextureSlice sourceSlice, GpuGraphResourceId destination, TextureSlice destinationSlice);
    [[nodiscard]] b8 captureClearBuffer(GpuTaskId task, GpuSubmissionPacketId packet, GpuPhysicalQueueId queue, GpuGraphResourceId destination, u32 clearValue);
    [[nodiscard]] b8 captureClearTexture(GpuTaskId task, GpuSubmissionPacketId packet, GpuPhysicalQueueId queue, GpuGraphResourceId destination, const GpuClearTextureTaskDesc& clearDesc);
    [[nodiscard]] b8 captureClearTextureRectUInt(GpuTaskId task, GpuSubmissionPacketId packet, GpuPhysicalQueueId queue, GpuGraphResourceId destination, const GpuClearTextureRectUIntTaskDesc& clearDesc);


private:
    [[nodiscard]] b8 append(const GpuCommandIrBuiltinTaskRecord& record);
    [[nodiscard]] b8 appendUpload(GpuCommandIrBuiltinTaskRecord record, BinaryByteView bytes);
    [[nodiscard]] b8 appendCommandBytes(const GpuCommandIrBuiltinTaskRecord& record);
    [[nodiscard]] b8 appendRasterBytes(
        GpuTaskId task,
        GpuSubmissionPacketId packet,
        GpuPhysicalQueueId queue,
        BinaryByteView encoded,
        BinaryByteView blob,
        GpuCommandIrRasterStateOwner* stateOwner,
        GpuCommandIrRasterHeapOwner* heapOwner,
        GpuCommandIrComputeStateOwner* computeStateOwner = nullptr,
        GpuCommandIrComputeHeapOwner* computeHeapOwner = nullptr
    );
    [[nodiscard]] GpuCommandIrOwnerAnchor retainDescriptorHeapLease(GpuDescriptorHeap& heap, GraphicsArena& ownerArena);
    void writeStreamHeader()noexcept;
    void finalizeAppendedRecord(u64 graphGeneration, u64 planGeneration)noexcept;
    void rollbackPrefix(usize recordCount, u64 graphGeneration, u64 planGeneration, u64 attemptGeneration)noexcept;


private:
    GraphicsVector<usize> m_recordEndOffsets;
    GraphicsVector<usize> m_blobEndOffsets;
    GraphicsVector<u64> m_recordSerials;
    GraphicsBytes m_commandBytes;
    GraphicsBytes m_blobBytes;
    GpuCommandIrOwnerTable* m_owners = nullptr;
    mutable GraphicsBytes m_packedBytes;
    GraphicsArena& m_arena;
    mutable b8 m_packedDirty = true;
    u64 m_ownerIdentity = 0u;
    u64 m_resetEpoch = 1u;
    u64 m_nextSerial = 1u;
    u64 m_graphGeneration = 0u;
    u64 m_planGeneration = 0u;
    u64 m_recordingAttemptGeneration = 0u;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

