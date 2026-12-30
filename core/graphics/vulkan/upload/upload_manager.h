// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <core/graphics/vulkan/context/backend_resource_context.h>
#include <core/graphics/vulkan/context/backend_core_context.h>
#include <core/graphics/vulkan/buffer/backend_buffer.h>
#include <core/graphics/vulkan/commands/backend_command_tracking.h>
#include <core/graphics/vulkan/queue/backend_queue.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct BufferSuballocation{
    NotNull<Buffer*> buffer;
    u64 offset = 0u;
    void* cpuAddress = nullptr;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct UploadManagerChunk final : public RefCounter<GraphicsResource>{
    BufferHandle buffer;
    UploadManager* manager = nullptr;
    TrackedCommandBuffer* owner = nullptr;
    UploadManagerChunk* previousListChunk = nullptr;
    UploadManagerChunk* nextListChunk = nullptr;
    UploadManagerChunk* nextOwnerChunk = nullptr;
    usize chunkVectorIndex = 0u;
    u64 nativeRecordingID = 0u;
    u64 size = 0u;
    u64 allocated = 0u;
    u64 ownerStartAllocated = 0u;
    u64 version = 0u;
    GpuPhysicalQueueId physicalQueue;


public:
    UploadManagerChunk(BufferHandle buf, u64 chunkNativeRecordingID, GpuPhysicalQueueId queue, u64 sz, CpuTaskScheduler& pool, UploadManager* chunkManager, TrackedCommandBuffer& chunkOwner)noexcept;
    virtual ~UploadManagerChunk()noexcept override;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class UploadManager final : NoCopy{
    friend class CommandList;
    friend class Device;


private:
    struct ChunkKind{
        enum Enum : u8{
            Upload,
            Scratch,
            AccelStructBuildInput,
        };
    };


private:
    using BufferChunk = UploadManagerChunk;


private:
    using BufferChunkPtr = RefCountPtr<BufferChunk>;
    using BufferChunkList = Vector<BufferChunkPtr, Alloc::GlobalArena>;


private:
    struct QueueChunkLedger{
        GpuPhysicalQueueId queue;
        BufferChunkList chunks;
        BufferChunk* firstActiveChunk = nullptr;
        BufferChunk* firstRetiredChunk = nullptr;
        BufferChunk* lastRetiredChunk = nullptr;
        u64 lastKnownCompletedVersion = 0u;


    public:
        QueueChunkLedger(GraphicsArena& arena, GpuPhysicalQueueId value)noexcept
            : queue(value)
            , chunks(arena)
        {}
    };


private:
    static constexpr u8 s_UploadBit = static_cast<u8>(1u << static_cast<usize>(ChunkKind::Upload));
    static constexpr u8 s_ScratchBit = static_cast<u8>(1u << static_cast<usize>(ChunkKind::Scratch));
    static constexpr u8 s_AccelInputBit = static_cast<u8>(1u << static_cast<usize>(ChunkKind::AccelStructBuildInput));


private:
    [[nodiscard]] static Expected<BufferSuballocation> TrySuballocateFromChunk(BufferChunk& chunk, u64 size, u32 alignment)noexcept;


public:
    UploadManager(Device& parent, u64 defaultChunkSize, u64 memoryLimit, ChunkKind::Enum chunkKind);
    ~UploadManager()noexcept;


public:
    void clear()noexcept;
    [[nodiscard]] Expected<BufferSuballocation> suballocateBuffer(TrackedCommandBuffer* owner, u64 size, u64 nativeRecordingID, GpuPhysicalQueueId queue, u32 alignment = s_DefaultUploadSuballocationAlignment);
    void submitChunks(GpuPhysicalQueueId queue, u64 submittedVersion, Span<const Queue::SubmissionCommandListIdentity> submittedCommandLists)noexcept;
    void discardChunks(GpuPhysicalQueueId queue, u64 nativeRecordingID, u64 reusableVersion, TrackedCommandBuffer* owner)noexcept;
    void abandonChunks(GpuPhysicalQueueId queue, u64 nativeRecordingID, TrackedCommandBuffer* owner)noexcept;


private:
    [[nodiscard]] b8 supportsTailContinuation()const noexcept{
        return m_chunkKind == ChunkKind::Upload || m_chunkKind == ChunkKind::AccelStructBuildInput;
    }
    [[nodiscard]] Expected<BufferSuballocation> suballocateBufferSlow(TrackedCommandBuffer* owner, BufferChunk* cachedChunk, u64 size, u64 nativeRecordingID, GpuPhysicalQueueId queue, u32 alignment, usize chunkSlot, u8 slotBit);
    void collectCompletedChunks();
    void trimRetiredChunksLocked(GpuPhysicalQueueId queue, u64 completedVersion)noexcept;
    [[nodiscard]] QueueChunkLedger* findQueueLedgerLocked(GpuPhysicalQueueId queue)noexcept;
    [[nodiscard]] QueueChunkLedger& findOrCreateQueueLedgerLocked(GpuPhysicalQueueId queue);
    void linkActiveChunkLocked(QueueChunkLedger& ledger, BufferChunk& chunk)noexcept;
    void unlinkActiveChunkLocked(QueueChunkLedger& ledger, BufferChunk& chunk)noexcept;
    void linkRetiredChunkHeadLocked(QueueChunkLedger& ledger, BufferChunk& chunk)noexcept;
    void linkRetiredChunkTailLocked(QueueChunkLedger& ledger, BufferChunk& chunk)noexcept;
    void unlinkRetiredChunkLocked(QueueChunkLedger& ledger, BufferChunk& chunk)noexcept;
    void retireChunkLocked(QueueChunkLedger& ledger, BufferChunk& chunk, u64 version, b8 linkAtHead)noexcept;
    void retireSubmittedChunksLocked(GpuPhysicalQueueId queue, u64 version, Span<const Queue::SubmissionCommandListIdentity> submittedCommandLists)noexcept;
    void retireOwnerChunksLocked(GpuPhysicalQueueId queue, u64 reusableVersion, u64 nativeRecordingID, TrackedCommandBuffer& owner)noexcept;


private:
    Device& m_device;
    u64 m_defaultChunkSize;
    u64 m_memoryLimit;
    Futex m_mutex;
    ChunkKind::Enum m_chunkKind;
    u64 m_retiredChunkBytes = 0;
    Atomic<b8> m_hasAnyChunks{ false };

    GraphicsDeque<QueueChunkLedger> m_queueChunkLedgers;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


inline Expected<BufferSuballocation> UploadManager::TrySuballocateFromChunk(BufferChunk& chunk, const u64 size, const u32 alignment)noexcept{
    u64 alignedOffset = chunk.allocated;
    if(alignment > 1u){
        const u64 align64 = static_cast<u64>(alignment);
        if((align64 & (align64 - 1u)) == 0u){
            const u64 mask = align64 - 1u;
            if(alignedOffset > Limit<u64>::s_Max - mask)
                return MakeUnexpected(Failure{});
            alignedOffset = (alignedOffset + mask) & ~mask;
        }
        else{
            const auto checked = AlignUpChecked<u64>(alignedOffset, align64);
            if(!checked)
                return MakeUnexpected(Failure{});
            alignedOffset = *checked;
        }
    }
    if(alignedOffset > chunk.size || size > chunk.size - alignedOffset)
        return MakeUnexpected(Failure{});

    Buffer& buffer = *chunk.buffer;
    void* const cpuAddress = buffer.m_mappedMemory ? static_cast<u8*>(buffer.m_mappedMemory) + alignedOffset : nullptr;

    chunk.allocated = alignedOffset + size;
    return BufferSuballocation{ MakeNotNull(&buffer), alignedOffset, cpuAddress };
}

inline Expected<BufferSuballocation> UploadManager::suballocateBuffer(TrackedCommandBuffer* const owner, const u64 size, const u64 nativeRecordingID, const GpuPhysicalQueueId queue, const u32 alignment){
    if(!owner || nativeRecordingID == 0u)
        return MakeUnexpected(Failure{});
    const usize chunkSlot = static_cast<usize>(m_chunkKind);
    const u8 slotBit = static_cast<u8>(1u << chunkSlot);
    FOUNDATION_ASSERT(chunkSlot < owner->m_activeUploadChunks.size());

    BufferChunk* const cachedChunk = owner->m_activeUploadChunks[chunkSlot];
    if(cachedChunk && cachedChunk->manager == this && cachedChunk->owner == owner && cachedChunk->nativeRecordingID == nativeRecordingID && cachedChunk->physicalQueue == queue){
        const auto fastResult = TrySuballocateFromChunk(*cachedChunk, size, alignment);
        if(fastResult){
            FOUNDATION_ASSERT((owner->m_usedUploadChunkMask & slotBit) != 0u);
            return fastResult;
        }
    }

    return suballocateBufferSlow(owner, cachedChunk, size, nativeRecordingID, queue, alignment, chunkSlot, slotBit);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

