// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <core/graphics/vulkan/context/backend_resource_context.h>
#include <core/graphics/vulkan/context/backend_core_context.h>
#include <core/graphics/vulkan/backend_forward.h>
#include <core/graphics/vulkan/buffer/backend_buffer.h>

#include <core/graphics/rhi/command.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class UploadStagingLease final : public RefCounter<GraphicsResource>{
    friend class GraphUploadStagingPool;
    friend class CommandList;
    friend class Device;


public:
    UploadStagingLease(
        CpuTaskScheduler& pool,
        Alloc::GlobalArena& arena,
        BufferHandle chunkBuffer,
        GraphUploadStagingPool* owner,
        u64 chunkSizeBytes,
        usize physicalQueueCount,
        u16 generation
    )
        : RefCounter<GraphicsResource>(pool)
        , m_objectArena(arena)
        , m_buffer(Move(chunkBuffer))
        , m_ownerPool(owner)
        , m_sizeBytes(chunkSizeBytes)
        , m_submittedVersions(physicalQueueCount, 0u, arena)
        , m_deviceGeneration(generation)
    {}
    virtual ~UploadStagingLease()noexcept override = default;


private:
    Alloc::GlobalArena& m_objectArena;
    BufferHandle m_buffer;
    Atomic<GraphUploadStagingPool*> m_ownerPool{ nullptr };
    u64 m_sizeBytes = 0u;
    u64 m_allocatedBytes = 0u;
    GraphicsVector<u64> m_submittedVersions;
    u16 m_deviceGeneration = 0u;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class GraphUploadStagingPool final : NoCopy{
    friend class Device;
    friend class CommandList;


public:
    static void OnCommandListAccepted(void* context, const QueueSubmissionToken& submissionToken)noexcept;
    static void OnCommandListDiscarded(void* context)noexcept;


private:
    [[nodiscard]] static Expected<u64> ComputeEffectiveAlignment(const Device& device, u32 requestedAlignment)noexcept;
    [[nodiscard]] static Expected<u64> TrySuballocateFromChunkLocked(UploadStagingLease& chunk, u64 byteSize, u64 alignment)noexcept;


public:
    GraphUploadStagingPool(Device& parent, u64 defaultChunkSize, u64 memoryLimit)noexcept;
    ~GraphUploadStagingPool()noexcept;


public:
    [[nodiscard]] Expected<GpuUploadStagingSlice> allocateSlice(u64 byteSize, u32 alignment);
    void collectCompletedChunks()noexcept;
    void clear()noexcept;
    [[nodiscard]] GpuUploadStagingPoolStatistics statistics()const noexcept;


private:
    [[nodiscard]] b8 isChunkGpuIdleLocked(const UploadStagingLease& chunk)const noexcept;
    void resetChunkForReuseLocked(UploadStagingLease& chunk)noexcept;
    [[nodiscard]] GpuUploadStagingSlice makeSliceLocked(UploadStagingLease& chunk, u64 offsetBytes, u64 byteSize)noexcept;


private:
    Device& m_device;
    u64 m_defaultChunkSize = 0u;
    u64 m_memoryLimit = 0u;
    mutable Futex m_mutex;
    GraphicsVector<UploadStagingLeaseHandle> m_chunks;
    UploadStagingLease* m_activeChunk = nullptr;
    u64 m_totalSliceCount = 0u;
    u64 m_recycledChunkCount = 0u;
    u64 m_evictedChunkCount = 0u;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

