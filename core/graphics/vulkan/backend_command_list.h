// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "module.h"
#include "backend_forward.h"

#include <core/task/cpu/scheduler.h>

#include "command_buffer_resource_references.h"
#include "heap_binding_contract.h"
#include "host_readback_sync.h"
#include "native_resource_provenance.h"
#include "native_queue_state.h"
#include "submitted_command_buffer_owner_lookup.h"

#include <global/gpu_span.h>
#include <global/inplace_function.h>
#include <global/span.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


inline constexpr TStringView s_CloseCommandListOperation = FOUNDATION_TEXT("close command list");
inline constexpr TStringView s_OwnershipReleaseBarriersOperation = FOUNDATION_TEXT("append ownership-release barriers");
inline constexpr TStringView s_DispatchRaysOperation = FOUNDATION_TEXT("dispatch rays");
inline constexpr TStringView s_DispatchRaysIndirectOperation = FOUNDATION_TEXT("dispatch rays indirect");
inline constexpr TStringView s_CopyBufferOperation = FOUNDATION_TEXT("copy buffer");
inline constexpr TStringView s_ClearTextureBoxOperation = FOUNDATION_TEXT("clear texture box");
inline constexpr TStringView s_ReleaseTextureOwnershipOperation = FOUNDATION_TEXT("release texture ownership");
inline constexpr TStringView s_SetPushConstantsOperation = FOUNDATION_TEXT("set push constants");
inline constexpr TStringView s_SetGraphicsStateOperation = FOUNDATION_TEXT("set graphics state");
inline constexpr TStringView s_SetMeshletStateOperation = FOUNDATION_TEXT("set meshlet state");

inline constexpr TStringView s_DataIsNullReason = FOUNDATION_TEXT("data is null");
inline constexpr TStringView s_StagingAllocationFailedReason = FOUNDATION_TEXT("staging allocation failed");
inline constexpr TStringView s_NativeBufferAliasReason = FOUNDATION_TEXT("distinct buffer objects alias the same native buffer");
inline constexpr TStringView s_TextureNotReadyForQueueReason = FOUNDATION_TEXT("texture is not ready for this exact command queue");
inline constexpr TStringView s_BufferNotReadyForQueueReason = FOUNDATION_TEXT("buffer is not ready for this exact command queue");
inline constexpr TStringView s_MeshShaderUnavailableReason = FOUNDATION_TEXT("mesh shader feature or entry point is unavailable");

inline constexpr u32 s_GraphicsExtraBufferStateCount = 2u;


FOUNDATION_INLINE void CommandBufferResourceReferences::retainBuffer(Buffer& buffer){
    if(m_lastRetainedBuffer == &buffer)
        return;
    GraphicsResource* const key = &buffer;
    if((findCacheFlags(key) & (s_FlagOwned | s_FlagBuffer)) == (s_FlagOwned | s_FlagBuffer)){
        m_lastRetainedResource = key;
        m_lastRetainedBuffer = &buffer;
        return;
    }
    retainBufferSlow(buffer);
}

FOUNDATION_INLINE void CommandBufferResourceReferences::trackRetainedBuffer(Buffer& buffer){
    if(m_lastRetainedBuffer == &buffer)
        return;
    if((findCacheFlags(&buffer) & s_FlagBuffer) != 0u)
        return;
    trackRetainedBufferSlow(buffer);
}

FOUNDATION_INLINE void CommandBufferResourceReferences::retainTexture(Texture& texture){
    if(m_lastRetainedTexture == &texture)
        return;
    GraphicsResource* const key = &texture;
    if((findCacheFlags(key) & (s_FlagOwned | s_FlagTexture)) == (s_FlagOwned | s_FlagTexture)){
        m_lastRetainedResource = key;
        m_lastRetainedTexture = &texture;
        return;
    }
    retainTextureSlow(texture);
}

FOUNDATION_INLINE void CommandBufferResourceReferences::trackRetainedTexture(Texture& texture){
    if(m_lastRetainedTexture == &texture)
        return;
    if((findCacheFlags(&texture) & s_FlagTexture) != 0u)
        return;
    trackRetainedTextureSlow(texture);
}

FOUNDATION_INLINE void CommandBufferResourceReferences::retainFramebuffer(Framebuffer& framebuffer){
    if(m_lastRetainedFramebuffer == &framebuffer)
        return;
    GraphicsResource* const key = &framebuffer;
    if((findCacheFlags(key) & (s_FlagOwned | s_FlagFramebuffer)) == (s_FlagOwned | s_FlagFramebuffer)){
        m_lastRetainedResource = key;
        m_lastRetainedFramebuffer = &framebuffer;
        return;
    }
    retainFramebufferSlow(framebuffer);
}


class CommandList final : public RefCounter<GraphicsResource>{
    friend class ::NWB::Core::GpuRecordedGraph;
    friend class ::NWB::Core::GpuTimingMeasure;
    friend class ::NWB::Core::GpuTimingSubmissionTicket;
    friend class ::NWB::Core::GpuNativePacketRecorder;
    friend class ::NWB::Core::GpuTaskScheduler;
    friend class Device;
    friend class FramebufferRenderingPreparation;
    friend class GpuDescriptorHeap;
    friend class Queue;


private:
    class BufferOwnershipTransfer;

    struct BufferOwnershipRelease{
        BufferRange range;
        GpuPhysicalQueueId destinationQueue;
    };


    struct MarkerStackEntry{
        CommandMarkerRecordingToken token;
#if !defined(NWB_FINAL)
        b8 usesDebugUtils = false;
#endif
        b8 usesGpuMarkers = false;
    };

    struct GraphicsBufferStateEntry{
        Buffer* buffer;
        ResourceStates::Mask state;
    };

    struct GraphicsBufferStateTable{
        Array<GraphicsBufferStateEntry, s_MaxVertexAttributes + s_GraphicsExtraBufferStateCount> entries;
        u32 count = 0u;
    };

    class BarrierBatchScope final : NoCopy{
    public:
        explicit BarrierBatchScope(CommandList& commandList)noexcept
            : m_commandList(&commandList)
        {
            m_commandList->beginBarrierBatch();
        }
        ~BarrierBatchScope()noexcept{
            if(m_commandList)
                m_commandList->endBarrierBatch();
        }

    private:
        CommandList* m_commandList = nullptr;
    };


private:
    static constexpr u8 s_GraphPublicationUnowned = 0u;
    static constexpr u8 s_GraphPublicationRecording = 1u;
    static constexpr u8 s_GraphPublicationRecorded = 2u;
    static constexpr u8 s_GraphPublicationSubmitting = 3u;
    static constexpr u8 s_GraphPublicationReading = 4u;
    static constexpr u8 s_GraphPublicationRevoking = 5u;


private:
    class GraphPublicationReadOwnership final : NoCopy{
        friend class CommandList;


    private:
        explicit GraphPublicationReadOwnership(const CommandList& commandList)noexcept;
        ~GraphPublicationReadOwnership()noexcept;


    private:
        const CommandList& m_commandList;
        b8 m_readable = false;
        b8 m_acquired = false;
    };

    class GraphRecordingOwnership final : NoCopy{
        friend class ::NWB::Core::GpuNativePacketRecorder;
        friend class CommandList;
        friend class GraphPublicationReadOwnership;


    private:
        struct Capability{
            const CommandList* commandList = nullptr;
            u64 recordingLeaseSerial = 0u;
            Capability* previous = nullptr;
        };


    private:
        [[nodiscard]] static Capability*& CurrentCapability()noexcept{
            static thread_local Capability* s_CurrentCapability = nullptr;
            return s_CurrentCapability;
        }
        [[nodiscard]] static b8 HasCapability(const CommandList& commandList, const u64 recordingLeaseSerial)noexcept{
            for(const Capability* capability = CurrentCapability(); capability; capability = capability->previous){
                if(capability->commandList == &commandList && capability->recordingLeaseSerial == recordingLeaseSerial)
                    return true;
            }
            return false;
        }


    private:
        GraphRecordingOwnership(CommandList& commandList, u64 recordingLeaseSerial);
        ~GraphRecordingOwnership()noexcept;


    private:
        [[nodiscard]] b8 finish(b8 semanticSuccess, CommandListResourceStateHandoff* finalStates);
        void publish()noexcept;
        void release()noexcept;
        void attachCapability()noexcept;
        void detachCapability()noexcept;


    private:
        CommandList& m_commandList;
        u64 m_recordingLeaseSerial = 0u;
        Capability m_capability;
        b8 m_acquired = false;
        b8 m_capabilityAttached = false;
    };

    class GraphSubmissionOwnership final : NoCopy{
        friend class ::NWB::Core::GpuTaskScheduler;


    public:
        explicit GraphSubmissionOwnership(CommandList& commandList)noexcept;
        ~GraphSubmissionOwnership()noexcept;


    private:
        void accept()noexcept;
        void release()noexcept;


    private:
        CommandList& m_commandList;
        u64 m_recordingLeaseSerial = 0u;
        b8 m_acquired = false;
    };


public:
    CommandList(Device& device, const CommandListParameters& params);
    virtual ~CommandList()noexcept override;


public:
    void open(const CommandListResourceStateHandoff* initialStates = nullptr);
    void open(const CommandListResourceStateHandoff& initialStates){ open(&initialStates); }
    void close(CommandListResourceStateHandoff* finalStates = nullptr);
    void close(CommandListResourceStateHandoff& finalStates){ close(&finalStates); }
    [[nodiscard]] b8 hasCommandBuffer()const noexcept{
        const GraphPublicationReadOwnership ownership(*this);
        return ownership.m_readable && matchesNativeLeaseIdentity();
    }
    [[nodiscard]] b8 isRecording()const noexcept{
        const GraphPublicationReadOwnership ownership(*this);
        return ownership.m_readable && isRecordingUnchecked();
    }
    [[nodiscard]] b8 commandRecordingFailed()const noexcept{
        const GraphPublicationReadOwnership ownership(*this);
        return ownership.m_readable && commandRecordingFailedUnchecked();
    }
    void markResourcePreparationFailed(){
        rejectCommandRecording(FOUNDATION_TEXT("resource preparation"), FOUNDATION_TEXT("GPU resource staging failed"));
    }
    [[nodiscard]] u64 recordingLeaseSerial()const noexcept{
        const GraphPublicationReadOwnership ownership(*this);
        return ownership.m_readable ? m_recordingLeaseSerial : 0u;
    }

    [[nodiscard]] b8 matchesRecordingLease(u64 serial)const noexcept{
        const GraphPublicationReadOwnership ownership(*this);
        return ownership.m_readable && matchesRecordingLeaseUnchecked(serial);
    }

    [[nodiscard]] FOUNDATION_INLINE b8 isRecordingLeaseHealthy(const u64 serial)const noexcept{
        if(m_recordingFastCapabilityMask != 0u && serial != 0u && m_recordingLeaseSerial == serial && hasFastGraphRecordingAccess())
            return true;
        return matchesRecordingLease(serial) && !commandRecordingFailed();
    }

    [[nodiscard]] b8 isRenderPassActive()const noexcept{
        const GraphPublicationReadOwnership ownership(*this);
        return ownership.m_readable && m_renderPassActive;
    }
    [[nodiscard]] b8 hasPendingOwnershipReleases()const noexcept{
        return !m_textureOwnershipReleaseDestinations.empty() || !m_bufferOwnershipReleaseDestinations.empty();
    }
    [[nodiscard]] const GpuPhysicalQueueInfo* getCachedPhysicalQueueInfo()const noexcept{
        return m_hasCachedPhysicalQueueInfo ? &m_cachedPhysicalQueueInfo : nullptr;
    }
    void clearState();
    void beginRenderPass(Framebuffer& framebuffer, const RenderPassParameters& params);
    void endRenderPass();

    void setResourceStatesForFramebuffer(Framebuffer& framebuffer);
    void commitBarriers();
    void beginBarrierBatch()noexcept;
    void endBarrierBatch()noexcept;

    void setTextureState(Texture* textureResource, TextureSubresourceSet subresources, ResourceStates::Mask stateBits, b8 forceMemoryDependency = false);
    void setTextureState(Texture& textureResource, TextureSubresourceSet subresources, ResourceStates::Mask stateBits, b8 forceMemoryDependency = false){
        setTextureState(&textureResource, subresources, stateBits, forceMemoryDependency);
    }
    void setBufferState(Buffer* bufferResource, ResourceStates::Mask stateBits, b8 forceMemoryDependency = false, BufferRange range = s_EntireBuffer);
    void setBufferState(Buffer& bufferResource, ResourceStates::Mask stateBits, b8 forceMemoryDependency = false, BufferRange range = s_EntireBuffer){
        setBufferState(&bufferResource, stateBits, forceMemoryDependency, range);
    }
    void setAccelStructState(RayTracingAccelStruct* accelStructResource, ResourceStates::Mask stateBits, b8 forceMemoryDependency = false);
    void setAccelStructState(RayTracingAccelStruct& accelStructResource, ResourceStates::Mask stateBits, b8 forceMemoryDependency = false){
        setAccelStructState(&accelStructResource, stateBits, forceMemoryDependency);
    }
    void releaseTextureOwnership(Texture* textureResource, TextureSubresourceSet subresources, GpuPhysicalQueueId destinationQueue);
    void releaseTextureOwnership(Texture& textureResource, TextureSubresourceSet subresources, GpuPhysicalQueueId destinationQueue){
        releaseTextureOwnership(&textureResource, subresources, destinationQueue);
    }
    void releaseBufferOwnership(Buffer* bufferResource, GpuPhysicalQueueId destinationQueue, BufferRange range = s_EntireBuffer);
    void releaseBufferOwnership(Buffer& bufferResource, GpuPhysicalQueueId destinationQueue, BufferRange range = s_EntireBuffer){
        releaseBufferOwnership(&bufferResource, destinationQueue, range);
    }

    void clearTextureFloat(Texture& texture, TextureSubresourceSet subresources, const Color& clearColor);
    void clearTextureRectFloat(Texture& texture, TextureSubresourceSet subresources, const Rect& rect, const Color& clearColor);
    void clearTextureBoxFloat(Texture& texture, TextureSubresourceSet subresources, const Box& box, const Color& clearColor);
    void clearDepthStencilTexture(Texture& texture, TextureSubresourceSet subresources, b8 clearDepth, f32 depth, b8 clearStencil, u8 stencil);
    void clearDepthStencilTextureRect(Texture& texture, TextureSubresourceSet subresources, const Rect& rect, b8 clearDepth, f32 depth, b8 clearStencil, u8 stencil){
        clearDepthStencilTextureBox(texture, subresources, Box(rect, 0, Limit<i32>::s_Max), clearDepth, depth, clearStencil, stencil);
    }
    void clearDepthStencilTextureBox(Texture& texture, TextureSubresourceSet subresources, const Box& box, b8 clearDepth, f32 depth, b8 clearStencil, u8 stencil);
    void clearTextureUInt(Texture& texture, TextureSubresourceSet subresources, u32 clearColor){
        clearTextureUInt(texture, subresources, UIntColor(clearColor));
    }
    void clearTextureUInt(Texture& texture, TextureSubresourceSet subresources, const UIntColor& clearColor);
    void clearTextureRectUInt(Texture& texture, TextureSubresourceSet subresources, const Rect& rect, u32 clearColor){
        clearTextureRectUInt(texture, subresources, rect, UIntColor(clearColor));
    }
    void clearTextureRectUInt(Texture& texture, TextureSubresourceSet subresources, const Rect& rect, const UIntColor& clearColor);
    void clearTextureBoxUInt(Texture& texture, TextureSubresourceSet subresources, const Box& box, u32 clearColor){
        clearTextureBoxUInt(texture, subresources, box, UIntColor(clearColor));
    }
    void clearTextureBoxUInt(Texture& texture, TextureSubresourceSet subresources, const Box& box, const UIntColor& clearColor);
    void clearTextureInt(Texture& texture, TextureSubresourceSet subresources, i32 clearColor){
        clearTextureInt(texture, subresources, IntColor(clearColor));
    }
    void clearTextureInt(Texture& texture, TextureSubresourceSet subresources, const IntColor& clearColor);
    void clearTextureRectInt(Texture& texture, TextureSubresourceSet subresources, const Rect& rect, i32 clearColor){
        clearTextureRectInt(texture, subresources, rect, IntColor(clearColor));
    }
    void clearTextureRectInt(Texture& texture, TextureSubresourceSet subresources, const Rect& rect, const IntColor& clearColor);
    void clearTextureBoxInt(Texture& texture, TextureSubresourceSet subresources, const Box& box, i32 clearColor){
        clearTextureBoxInt(texture, subresources, box, IntColor(clearColor));
    }
    void clearTextureBoxInt(Texture& texture, TextureSubresourceSet subresources, const Box& box, const IntColor& clearColor);

    void copyTexture(Texture& dest, Texture& src, const TextureSlice& destSlice, const TextureSlice& srcSlice);
    void copyTexture(StagingTexture& dest, Texture& src, const TextureSlice& destSlice, const TextureSlice& srcSlice);
    void copyTexture(Texture& dest, StagingTexture& src, const TextureSlice& destSlice, const TextureSlice& srcSlice);
    [[nodiscard]] b8 tryWriteBuffer(Buffer& buffer, const void* data, usize dataSize, u64 destOffsetBytes = 0);
    template<GpuPodValue T>
    [[nodiscard]] b8 tryWriteBuffer(Buffer& buffer, const T& data, u64 destOffsetBytes = 0){
        return tryWriteBuffer(buffer, &data, sizeof(T), destOffsetBytes);
    }
    template<GpuContiguousPodContainer Container>
    [[nodiscard]] b8 tryWriteBuffer(Buffer& buffer, const Container& data, u64 destOffsetBytes = 0){
        return tryWriteBuffer(buffer, data.data(), ContiguousContainerByteSize(data), destOffsetBytes);
    }
    [[nodiscard]] b8 tryCopyBufferFromStaging(Buffer& buffer, const GpuUploadStagingSlice& slice, u64 destOffsetBytes = 0);
    void writeBuffer(Buffer& buffer, const void* data, usize dataSize, u64 destOffsetBytes = 0);
    template<GpuPodValue T>
    void writeBuffer(Buffer& buffer, const T& data, u64 destOffsetBytes = 0){
        writeBuffer(buffer, &data, sizeof(T), destOffsetBytes);
    }
    template<GpuContiguousPodContainer Container>
    void writeBuffer(Buffer& buffer, const Container& data, u64 destOffsetBytes = 0){
        writeBuffer(buffer, data.data(), ContiguousContainerByteSize(data), destOffsetBytes);
    }
    template<GpuContiguousPodContainer Container>
    [[nodiscard]] b8 tryWriteBufferPadded4(Buffer& buffer, const Container& data, const u64 destOffsetBytes = 0){
        const usize rawBytes = ContiguousContainerByteSize(data);
        if(rawBytes == 0u)
            return true;
        const usize alignedPrefix = rawBytes & ~usize(3u);
        if(alignedPrefix > 0u && !tryWriteBuffer(buffer, data.data(), alignedPrefix, destOffsetBytes))
            return false;
        const usize tailBytes = rawBytes - alignedPrefix;
        if(tailBytes > 0u){
            u32 paddedTail = 0u;
            FOUNDATION_MEMCPY(&paddedTail, sizeof(paddedTail), reinterpret_cast<const u8*>(data.data()) + alignedPrefix, tailBytes);
            return tryWriteBuffer(buffer, &paddedTail, sizeof(u32), destOffsetBytes + static_cast<u64>(alignedPrefix));
        }
        return true;
    }
    template<GpuContiguousPodContainer Container>
    void writeBufferPadded4(Buffer& buffer, const Container& data, const u64 destOffsetBytes = 0){
        if(!tryWriteBufferPadded4(buffer, data, destOffsetBytes))
            return;
    }
    void clearBufferUInt(Buffer& buffer, u32 clearValue);
    void copyBuffer(Buffer& dest, Buffer& src, u64 destOffsetBytes, u64 srcOffsetBytes, u64 dataSizeBytes);
    [[nodiscard]] b8 tryWriteTexture(Texture& dest, u32 arraySlice, u32 mipLevel, const void* data, usize rowPitch, usize depthPitch = 0, TextureUploadAspect::Enum aspect = TextureUploadAspect::Automatic);
    template<GpuContiguousPodContainer Container>
    [[nodiscard]] b8 tryWriteTexture(Texture& dest, u32 arraySlice, u32 mipLevel, const Container& data, usize rowPitch, usize depthPitch = 0, TextureUploadAspect::Enum aspect = TextureUploadAspect::Automatic){
        return tryWriteTexture(dest, arraySlice, mipLevel, data.data(), rowPitch, depthPitch, aspect);
    }
    [[nodiscard]] b8 canCopyBufferToTextureDirect(const Texture& dest, u32 arraySlice, u32 mipLevel, const GpuUploadStagingSlice& slice, usize rowPitch, usize depthPitch = 0, TextureUploadAspect::Enum aspect = TextureUploadAspect::Automatic)const noexcept;
    [[nodiscard]] b8 tryCopyBufferToTexture(Texture& dest, u32 arraySlice, u32 mipLevel, const GpuUploadStagingSlice& slice, usize rowPitch, usize depthPitch = 0, TextureUploadAspect::Enum aspect = TextureUploadAspect::Automatic);
    void resolveTexture(Texture& dest, Texture& src, const TextureSubresourceSet& dstSubresources, const TextureSubresourceSet& srcSubresources);

    void setPushConstants(const void* data, usize byteSize);
    template<GpuPodValue T>
    void setPushConstants(const T& data){
        setPushConstants(&data, sizeof(T));
    }
    template<GpuContiguousPodContainer Container>
    void setPushConstants(const Container& data){
        setPushConstants(data.data(), ContiguousContainerByteSize(data));
    }

    void setGraphicsState(const GraphicsState& state);
    void setScissorRect(const Rect& rect);
    void draw(const DrawArguments& args);
    void drawIndexed(const DrawArguments& args);
    void drawIndirect(u32 offsetBytes, u32 drawCount = 1);
    void drawIndexedIndirect(u32 offsetBytes, u32 drawCount = 1);

    void setComputeState(const ComputeState& state);
    void dispatch(u32 groupsX, u32 groupsY = 1, u32 groupsZ = 1);
    void dispatchIndirect(u32 offsetBytes);

    void setMeshletState(const MeshletState& state);
    void dispatchMesh(u32 groupsX, u32 groupsY = 1, u32 groupsZ = 1);
    void dispatchMeshIndirect(u32 offsetBytes, u32 drawCount = 1);

    void setRayTracingState(const RayTracingState& state);
    void dispatchRays(const RayTracingDispatchRaysArguments& args);
    void dispatchRaysIndirect(u32 offsetBytes = 0u);
    void buildBottomLevelAccelStruct(RayTracingAccelStruct* accelStructResource, const RayTracingGeometryDesc* geometries, usize numGeometries, RayTracingAccelStructBuildFlags::Mask buildFlags = RayTracingAccelStructBuildFlags::None);
    void buildBottomLevelAccelStruct(RayTracingAccelStruct& accelStructResource, const RayTracingGeometryDesc* geometries, usize numGeometries, RayTracingAccelStructBuildFlags::Mask buildFlags = RayTracingAccelStructBuildFlags::None){
        buildBottomLevelAccelStruct(&accelStructResource, geometries, numGeometries, buildFlags);
    }
    void buildBottomLevelAccelStruct(RayTracingAccelStruct& accelStructResource, const RayTracingGeometryDesc& geometry, RayTracingAccelStructBuildFlags::Mask buildFlags = RayTracingAccelStructBuildFlags::None){
        buildBottomLevelAccelStruct(&accelStructResource, &geometry, 1u, buildFlags);
    }
    template<GpuContiguousTypedContainer<RayTracingGeometryDesc> Container>
    void buildBottomLevelAccelStruct(RayTracingAccelStruct& accelStructResource, const Container& geometries, RayTracingAccelStructBuildFlags::Mask buildFlags = RayTracingAccelStructBuildFlags::None){
        buildBottomLevelAccelStruct(&accelStructResource, geometries.data(), geometries.size(), buildFlags);
    }
    void buildBottomLevelAccelStructs(const RayTracingBottomLevelBuildDesc* builds, usize numBuilds);
    template<GpuContiguousTypedContainer<RayTracingBottomLevelBuildDesc> Container>
    void buildBottomLevelAccelStructs(const Container& builds){
        buildBottomLevelAccelStructs(builds.data(), builds.size());
    }
    void buildTopLevelAccelStruct(RayTracingAccelStruct* accelStructResource, const RayTracingInstanceDesc* instances, usize numInstances, RayTracingAccelStructBuildFlags::Mask buildFlags = RayTracingAccelStructBuildFlags::None);
    void buildTopLevelAccelStruct(RayTracingAccelStruct& accelStructResource, const RayTracingInstanceDesc* instances, usize numInstances, RayTracingAccelStructBuildFlags::Mask buildFlags = RayTracingAccelStructBuildFlags::None){
        buildTopLevelAccelStruct(&accelStructResource, instances, numInstances, buildFlags);
    }
    void buildTopLevelAccelStruct(RayTracingAccelStruct& accelStructResource, const RayTracingInstanceDesc& instance, RayTracingAccelStructBuildFlags::Mask buildFlags = RayTracingAccelStructBuildFlags::None){
        buildTopLevelAccelStruct(&accelStructResource, &instance, 1u, buildFlags);
    }
    template<GpuContiguousTypedContainer<RayTracingInstanceDesc> Container>
    void buildTopLevelAccelStruct(RayTracingAccelStruct& accelStructResource, const Container& instances, RayTracingAccelStructBuildFlags::Mask buildFlags = RayTracingAccelStructBuildFlags::None){
        buildTopLevelAccelStruct(&accelStructResource, instances.data(), instances.size(), buildFlags);
    }
    void buildOpacityMicromap(RayTracingOpacityMicromap* opacityMicromapResource, const RayTracingOpacityMicromapDesc& ommDesc);
    void buildOpacityMicromap(RayTracingOpacityMicromap& opacityMicromapResource, const RayTracingOpacityMicromapDesc& ommDesc){
        buildOpacityMicromap(&opacityMicromapResource, ommDesc);
    }
    void buildTopLevelAccelStructFromBuffer(RayTracingAccelStruct* accelStructResource, Buffer* instanceBuffer, u64 instanceBufferOffset, usize numInstances, Span<const RayTracingAccelStructHandle> referencedBlases, RayTracingAccelStructBuildFlags::Mask buildFlags = RayTracingAccelStructBuildFlags::None);
    void buildTopLevelAccelStructFromBuffer(RayTracingAccelStruct& accelStructResource, Buffer& instanceBuffer, u64 instanceBufferOffset, usize numInstances, Span<const RayTracingAccelStructHandle> referencedBlases, RayTracingAccelStructBuildFlags::Mask buildFlags = RayTracingAccelStructBuildFlags::None){
        buildTopLevelAccelStructFromBuffer(&accelStructResource, &instanceBuffer, instanceBufferOffset, numInstances, referencedBlases, buildFlags);
    }
    void executeMultiIndirectClusterOperation(const RayTracingClusterOperationDesc& opDesc);
    void convertCoopVecMatrices(CooperativeVectorConvertMatrixLayoutDesc const* convertDescs, usize numDescs);

    [[nodiscard]] b8 resetTimerQuery(TimerQuery& query);
    [[nodiscard]] b8 canRecordTimerQueryHere()const noexcept;
    [[nodiscard]] b8 canResetTimerQueryHere()const noexcept;
    [[nodiscard]] Expected<TimerQueryRecordingToken> beginTimerQuery(TimerQuery& query);
    [[nodiscard]] b8 endTimerQuery(TimerQuery& query, const TimerQueryRecordingToken& token);
    [[nodiscard]] b8 endTimerQueryFromExistingClaim(TimerQuery& query, const TimerQueryRecordingToken& token)noexcept;
    void beginMarker(const AStringView name);
    void endMarker();
    void abandonMarker()noexcept;

    void setTaskBarrierCapabilities(GpuQueueCapability::Mask capabilities)noexcept;
    void resetTaskBarrierCapabilities()noexcept;

#if defined(NWB_DEBUG)
    void beginTaskCapabilityTracking(GpuQueueCapability::Mask declaredCapabilities)noexcept;
    [[nodiscard]] GpuQueueCapability::Mask endTaskCapabilityTracking()noexcept;
    void cancelTaskCapabilityTracking()noexcept;
#endif

    void beginTrackingTextureState(Texture* texture, TextureSubresourceSet subresources, ResourceStates::Mask stateBits);
    void beginTrackingTextureState(Texture& texture, TextureSubresourceSet subresources, ResourceStates::Mask stateBits){
        beginTrackingTextureState(&texture, subresources, stateBits);
    }
    void beginTrackingBufferState(Buffer* buffer, ResourceStates::Mask stateBits, BufferRange range = s_EntireBuffer);
    void beginTrackingBufferState(Buffer& buffer, ResourceStates::Mask stateBits, BufferRange range = s_EntireBuffer){
        beginTrackingBufferState(&buffer, stateBits, range);
    }
    void transitionBindlessResources(const GpuDescriptorHeap& heap, Span<const GpuResourceBinding> bindings, BufferRange indirectRange = s_EntireBuffer, Buffer* indirectBuffer = nullptr);
    void transitionBindlessResources(Buffer& indirectBuffer, const GpuDescriptorHeap& heap, const Span<const GpuResourceBinding> bindings, const BufferRange indirectRange = s_EntireBuffer){
        transitionBindlessResources(heap, bindings, indirectRange, &indirectBuffer);
    }
    template<usize N>
    void transitionBindlessResources(const GpuDescriptorHeap& heap, const GpuResourceBindings<N>& bindings, const BufferRange indirectRange = s_EntireBuffer, Buffer* const indirectBuffer = nullptr){
        transitionBindlessResources(heap, Span<const GpuResourceBinding>(bindings.data(), bindings.size()), indirectRange, indirectBuffer);
    }
    template<usize N>
    void transitionBindlessResources(Buffer& indirectBuffer, const GpuDescriptorHeap& heap, const GpuResourceBindings<N>& bindings, const BufferRange indirectRange = s_EntireBuffer){
        transitionBindlessResources(heap, Span<const GpuResourceBinding>(bindings.data(), bindings.size()), indirectRange, &indirectBuffer);
    }
    void seedBufferState(Buffer* buffer, ResourceStates::Mask stateBits, BufferRange range = s_EntireBuffer);
    void seedBufferState(Buffer& buffer, ResourceStates::Mask stateBits, BufferRange range = s_EntireBuffer){
        seedBufferState(&buffer, stateBits, range);
    }
    void seedTextureState(Texture* texture, TextureSubresourceSet subresources, ResourceStates::Mask stateBits);
    void seedTextureState(Texture& texture, TextureSubresourceSet subresources, ResourceStates::Mask stateBits){
        seedTextureState(&texture, subresources, stateBits);
    }
    ResourceStates::Mask getTextureSubresourceState(Texture* texture, ArraySlice arraySlice, MipLevel mipLevel)noexcept;
    ResourceStates::Mask getTextureSubresourceState(Texture& texture, ArraySlice arraySlice, MipLevel mipLevel)noexcept{
        return getTextureSubresourceState(&texture, arraySlice, mipLevel);
    }
    ResourceStates::Mask getBufferState(Buffer* buffer, BufferRange range = s_EntireBuffer)noexcept;
    ResourceStates::Mask getBufferState(Buffer& buffer, BufferRange range = s_EntireBuffer)noexcept{
        return getBufferState(&buffer, range);
    }
    [[nodiscard]] ResourceStates::Mask getPermanentTextureState(Texture* texture)const noexcept;
    [[nodiscard]] ResourceStates::Mask getPermanentTextureState(Texture& texture)const noexcept{
        return getPermanentTextureState(&texture);
    }
    [[nodiscard]] ResourceStates::Mask getPermanentBufferState(Buffer* buffer)const noexcept;
    [[nodiscard]] ResourceStates::Mask getPermanentBufferState(Buffer& buffer)const noexcept{
        return getPermanentBufferState(&buffer);
    }
    [[nodiscard]] b8 hasExplicitTextureSubresourceState(Texture* texture, ArraySlice arraySlice, MipLevel mipLevel)const noexcept;
    [[nodiscard]] b8 hasExplicitTextureSubresourceState(Texture& texture, ArraySlice arraySlice, MipLevel mipLevel)const noexcept{
        return hasExplicitTextureSubresourceState(&texture, arraySlice, mipLevel);
    }
    [[nodiscard]] b8 hasExplicitBufferState(Buffer* buffer, BufferRange range = s_EntireBuffer, b8 requireKnown = false)const noexcept;
    [[nodiscard]] b8 hasExplicitBufferState(Buffer& buffer, BufferRange range = s_EntireBuffer, b8 requireKnown = false)const noexcept{
        return hasExplicitBufferState(&buffer, range, requireKnown);
    }

    Device& getDevice()noexcept{ return m_device; }

    [[nodiscard]] b8 addSubmissionCallback(const CommandListSubmissionCallback& callback);
    [[nodiscard]] u64 submissionScopeIdentity()noexcept;
    [[nodiscard]] b8 addSubmissionObserver(const InplaceFunction<64u, void(QueueSubmissionToken)>& observer);

    const CommandListParameters& getDescription()noexcept{ return m_desc; }

    [[nodiscard]] CommandListParameters getResolvedDescription()const noexcept{ return m_creationDesc; }


private:
    [[nodiscard]] b8 publicCommandStateAccessible()const noexcept;

    [[nodiscard]] b8 isRecordingUnchecked()const noexcept{ return m_isRecording && matchesNativeLeaseIdentity(); }

    [[nodiscard]] b8 commandRecordingFailedUnchecked()const noexcept{ return m_commandRecordingFailed; }

    [[nodiscard]] b8 matchesRecordingLeaseUnchecked(u64 serial)const noexcept{
        return serial != 0u && serial == m_recordingLeaseSerial && matchesActiveNativeLeaseIdentity();
    }
    [[nodiscard]] b8 canRecordTimerQueryHereUnchecked()const noexcept;
    [[nodiscard]] b8 canResetTimerQueryHereUnchecked()const noexcept;
    [[nodiscard]] Expected<TimerQueryRecordingEndpoints> inspectExactTimerQueryRecordingEndpoints(const TimerQueryRecordingToken& token, u64 recordingLeaseSerial)const noexcept;
    [[nodiscard]] b8 beginGraphRecordingOwnership(u64 recordingLeaseSerial);
    void publishGraphRecordingOwnership(u64 recordingLeaseSerial)noexcept;
    void cancelGraphRecordingOwnership(u64 recordingLeaseSerial)noexcept;
    void revokeGraphRecordingPublication(u64 recordingLeaseSerial)noexcept;
    [[nodiscard]] Expected<u64> beginGraphSubmissionOwnership()noexcept;
    void acceptGraphSubmissionOwnership(u64 recordingLeaseSerial)noexcept;
    void endGraphSubmissionOwnership(u64 recordingLeaseSerial)noexcept;
    void closeInternal(CommandListResourceStateHandoff* finalStates);
    void abortRecordingAttemptWithoutCallbacks()noexcept;
    void clearStateInternal();
    [[nodiscard]] b8 descriptionMatchesCreation()const noexcept{
        return m_desc.queueType == m_creationDesc.queueType && m_desc.physicalQueue == m_creationDesc.physicalQueue && m_desc.recordingWorkerDomain == m_creationDesc.recordingWorkerDomain && m_desc.recordingWorkerIndex == m_creationDesc.recordingWorkerIndex;
    }
    [[nodiscard]] const GpuPhysicalQueueInfo* cachedPhysicalQueueInfo()const noexcept{
        return m_hasCachedPhysicalQueueInfo ? &m_cachedPhysicalQueueInfo : nullptr;
    }
    [[nodiscard]] b8 matchesNativeLeaseIdentity()const noexcept;
    [[nodiscard]] b8 matchesActiveNativeLeaseIdentity()const noexcept;
    [[nodiscard]] b8 matchesSubmissionLease(GpuPhysicalQueueId executionQueue, CommandQueue::Enum executionQueueClass, b8 graphSubmissionAuthorized, u64* outGraphOwnershipSerial = nullptr)const noexcept;
    [[nodiscard]] b8 validateViewportState(const ViewportState& viewportState, TStringView operationName);
    [[nodiscard]] b8 resolveTrackedTextureSubresources(TextureSubresourceSet subresources, ResourceStates::Mask stateBits, TStringView operationName, Texture* texture, TextureSubresourceSet& outResolvedSubresources);
    [[nodiscard]] b8 validateTextureForGpuState(Texture* texture, ResourceStates::Mask requiredState, TStringView operationName, VkImageUsageFlags explicitRequiredUsage = 0u);
    [[nodiscard]] b8 validateBufferForGpuState(Buffer* buffer, ResourceStates::Mask requiredState, TStringView operationName, VkBufferUsageFlags explicitRequiredUsage = 0u);
    [[nodiscard]] b8 validateBufferForGpuStateValidated(Buffer* buffer, ResourceStates::Mask requiredState, TStringView operationName, VkBufferUsageFlags explicitRequiredUsage = 0u);
    [[nodiscard]] b8 validateBufferStateInit(Buffer* buffer, ResourceStates::Mask stateBits, BufferRange range, TStringView operationName);
    [[nodiscard]] static b8 CollectGraphicsBufferStates(const GraphicsState& state, GraphicsBufferStateTable& outTable)noexcept;
    [[nodiscard]] b8 validateGraphicsState(const GraphicsState& state, GraphicsBufferStateTable& outRequiredBufferStates);
    [[nodiscard]] b8 validateMeshletPipelineForFramebuffer(const MeshletPipeline& pipeline, const Framebuffer& framebuffer, TStringView operationName);
    [[nodiscard]] b8 validateMeshletState(const MeshletState& state);
    [[nodiscard]] Expected<NotNull<MeshletPipeline*>> validateMeshDispatchState(TStringView operationName, b8 requireIndirect);
    [[nodiscard]] b8 validateGraphicsDrawState(TStringView operationName, b8 indexed);
    [[nodiscard]] b8 validateGraphicsDrawArguments(const DrawArguments& arguments, b8 indexed, TStringView operationName);
    void invalidateGraphicsDrawValidationCache()noexcept{
        m_graphicsDrawStateValid = false;
        m_graphicsDrawIndexedValid = false;
        m_resolvedVertexBindingCount = 0u;
        m_graphicsHasInstanceVertexBindings = false;
    }
    void rebuildGraphicsDrawValidationCache()noexcept;
    void setRasterDynamicState(const RenderState& renderState, const Color& blendConstantColor, u8 dynamicStencilRefValue)noexcept;
    void setGraphicsBlendConstantsIfChanged(const Color& blendConstantColor)noexcept;
    void setGraphicsStencilReferenceIfChanged(u8 stencilRef)noexcept;
    [[nodiscard]] b8 transitionAndCommitIndirectArgumentBuffer(Buffer& buffer, u64 offsetBytes, u64 sizeBytes);
    void clearDirtyPipelineStates(u8 keepMask = 0u)noexcept;
    void updateActivePushConstantPipeline(VkPipelineLayout layout, u32 pushConstantBytes, GpuQueueCapability::Mask capability)noexcept;
    template<typename PipelineT>
    void applyRasterPipelineAndDynamicState(PipelineT* pipeline, b8 pipelineChanged, const Color& blendConstantColor, b8 blendConstantsChanged, u8 dynamicStencilRefValue, b8 dynamicStencilRefChanged, b8 updateDynamicStateOnBind)noexcept;
    void setBufferStateValidated(Buffer& buffer, ResourceStates::Mask stateBits, b8 forceMemoryDependency, const BufferRange& resolvedRange);
    void queueWriteBufferCopyAndBarrier(Buffer& buffer, VkBuffer srcVkBuf, u64 stagingOffset, u64 destOffsetBytes, u64 dataSize, ResourceStates::Mask permanentState);
    void setCopyDestBufferState(Buffer& buffer, const BufferRange& resolvedRange, ResourceStates::Mask stateBits = ResourceStates::CopyDest);
    void setCopyDestTextureState(Texture& texture, const TextureSubresourceSet& resolvedSubresources);
    void ensureReadOnlyBufferState(Buffer& buffer, ResourceStates::Mask requiredReadBit, const BufferRange& range = s_EntireBuffer);
    void flushPendingBufferCopies()noexcept;
    void resetPendingBufferCopies()noexcept{
        m_pendingBufferCopyCount = 0u;
        m_pendingCopyBarrierCount = 0u;
        m_pendingCopyMaxDstEnd = 0u;
        m_pendingCopySrc = VK_NULL_HANDLE;
        m_pendingCopyDst = VK_NULL_HANDLE;
        m_hasPendingBufferCopies = false;
    }
    void setResourceStatesForFramebufferValidated(Framebuffer& framebuffer);
    void setResourceStatesForGraphicsBuffers(const GraphicsBufferStateTable& requiredBufferStates);
    [[nodiscard]] b8 isTextureAdmittedToCommandQueue(const Texture& texture)const noexcept;
    [[nodiscard]] b8 isTextureReadyForCommandQueue(Texture* texture, VkImageUsageFlags requiredUsage = 0u)const noexcept;
    [[nodiscard]] b8 isBufferAdmittedToCommandQueue(const Buffer& buffer)const noexcept;
    [[nodiscard]] b8 isBufferReadyForCommandQueue(Buffer* buffer, VkBufferUsageFlags requiredUsage = 0u)const noexcept;
    [[nodiscard]] b8 resolveShaderTableRegions(
        TStringView operation,
        ShaderTable& shaderTable,
        VkStridedDeviceAddressRegionKHR& outRaygen,
        VkStridedDeviceAddressRegionKHR& outMiss,
        VkStridedDeviceAddressRegionKHR& outHit,
        VkStridedDeviceAddressRegionKHR& outCallable
    );
    [[nodiscard]] b8 validateTrackedTexturesReadyForClose();
    [[nodiscard]] b8 validateTrackedBuffersReadyForClose();
    [[nodiscard]] b8 validateTrackedResourcesReadyForSubmission()const;
    [[nodiscard]] b8 validateTrackedResourcesReadyForSubmissionFast()const;
    [[nodiscard]] b8 importResourceStateHandoff(Alloc::ScratchArena& scratchArena, const CommandListResourceStateHandoff& states);
    void exportResourceStateHandoff(CommandListResourceStateHandoff& states)const;
    void appendPendingOwnershipReleaseBarriers();
    void collectHostReadbackBuffers();
    void appendHostReadbackBarriers();
    void registerHostReadbackBuffer(Buffer& buffer);
    void registerHostReadbackStagingTexture(StagingTexture& stagingTexture);
    FOUNDATION_INLINE void retainResource(Buffer* const resource){
        if(resource)
            m_currentCmdBuf->m_resourceReferences.retainBuffer(*resource);
    }
    FOUNDATION_INLINE void retainResource(Texture* const resource){
        if(resource)
            m_currentCmdBuf->m_resourceReferences.retainTexture(*resource);
    }
    FOUNDATION_INLINE void retainResource(Framebuffer* const resource){
        if(resource)
            m_currentCmdBuf->m_resourceReferences.retainFramebuffer(*resource);
    }
    FOUNDATION_INLINE void retainResource(GraphicsResource* const resource){
        if(resource)
            m_currentCmdBuf->m_resourceReferences.retainResource(*resource);
    }
    FOUNDATION_INLINE void retainStagingBuffer(Buffer& buffer){
        const auto& stagingBuffers = m_currentCmdBuf->m_referencedStagingBuffers;
        if(!stagingBuffers.empty() && stagingBuffers.back().get() == &buffer)
            return;
        retainStagingBufferSlow(buffer);
    }
    void retainStagingBufferSlow(Buffer& buffer);
    void bindDescriptorBufferHeap(GpuDescriptorHeap& heap, const ComputePipeline& pipeline, Span<const GpuDescriptorHandle> accelStructHandles = {});
    void bindDescriptorBufferHeap(GpuDescriptorHeap& heap, const GraphicsPipeline& pipeline, Span<const GpuDescriptorHandle> accelStructHandles = {});
    void bindDescriptorBufferHeap(GpuDescriptorHeap& heap, const MeshletPipeline& pipeline, Span<const GpuDescriptorHandle> accelStructHandles = {});
    void bindDescriptorBufferHeap(GpuDescriptorHeap& heap, const RayTracingPipeline& pipeline, Span<const GpuDescriptorHandle> accelStructHandles = {});
    void bindDescriptorBufferHeapNative(GpuDescriptorHeap& heap, VkPipelineBindPoint bindPoint, const PipelineBindingState& pipelineBindings, Span<const GpuDescriptorHandle> accelStructHandles, TStringView operationName);
    void ensureDescriptorBuffersBound(DescriptorBufferManager& manager, const DescriptorBufferManager::BindingSnapshot& snapshot);
    void setViewportState(const ViewportState& viewportState, b8 updateViewport = true, b8 updateScissor = true);
    void bindVertexBuffersNative(Span<const VertexBufferBinding> vertexBuffers)noexcept;

    b8 beginDynamicRendering(Framebuffer& framebuffer, const RenderPassParameters& params);
    b8 beginDynamicRenderingDefault(Framebuffer& framebuffer);
    void endDynamicRendering();
    b8 ensureGraphicsRenderPass(Framebuffer* framebuffer);
    void endActiveRenderPass();
    void executePipelineBarrier(Span<VkMemoryBarrier2> memoryBarriers, Span<VkImageMemoryBarrier2> imageBarriers, Span<VkBufferMemoryBarrier2> bufferBarriers);
    void executePipelineBarrierValidated(Span<VkMemoryBarrier2> memoryBarriers, Span<VkImageMemoryBarrier2> imageBarriers, Span<VkBufferMemoryBarrier2> bufferBarriers, TStringView operationName);
    [[nodiscard]] FOUNDATION_INLINE b8 hasFastGraphRecordingAccess()const noexcept{
        const u8 pubState = m_graphPublicationState.load(MemoryOrder::acquire);
        if(pubState == s_GraphPublicationUnowned)
            return true;
        if(pubState == s_GraphPublicationRecording){
            const GraphRecordingOwnership::Capability* const cap = GraphRecordingOwnership::CurrentCapability();
            return cap && cap->commandList == this && cap->recordingLeaseSerial == m_graphRecordingOwnershipSerial.load(MemoryOrder::acquire);
        }
        return false;
    }
    [[nodiscard]] b8 validateCommandRecordingScopeSlow(TStringView operationName);
    [[nodiscard]] b8 recordAndValidateCommandCapabilitySlow(GpuQueueCapability::Mask requiredCapabilities, TStringView operationName);
    [[nodiscard]] FOUNDATION_INLINE b8 validateCommandRecordingScope(const TStringView operationName, const b8 flushPendingCopies = true){
        if(m_recordingFastCapabilityMask != 0u && hasFastGraphRecordingAccess()){
            if(flushPendingCopies && m_hasPendingBufferCopies)
                flushPendingBufferCopies();
            return true;
        }
        if(!validateCommandRecordingScopeSlow(operationName))
            return false;
        if(flushPendingCopies && m_hasPendingBufferCopies)
            flushPendingBufferCopies();
        return true;
    }
    [[nodiscard]] FOUNDATION_INLINE b8 recordAndValidateCommandCapability(const GpuQueueCapability::Mask requiredCapabilities, const TStringView operationName, const b8 flushPendingCopies = true){
        const u8 requiredBits = static_cast<u8>(requiredCapabilities);
        if(
            requiredBits != 0u
            && (m_recordingFastCapabilityMask & requiredBits) == requiredBits
#if defined(NWB_DEBUG)
            && !m_taskCapabilityTracking
#endif
            && hasFastGraphRecordingAccess()
        ){
            if(flushPendingCopies && m_hasPendingBufferCopies)
                flushPendingBufferCopies();
            return true;
        }
        if(!recordAndValidateCommandCapabilitySlow(requiredCapabilities, operationName))
            return false;
        if(flushPendingCopies && m_hasPendingBufferCopies)
            flushPendingBufferCopies();
        return true;
    }
    [[nodiscard]] b8 recordAndValidateAnyCommandCapability(GpuQueueCapability::Mask alternativeCapabilities, TStringView operationName);
    void rejectCommandRecording(TStringView operationName, TStringView reason);
    void invalidateCommandRecording()noexcept;
    void discardInvalidCommandBuffer();
    [[nodiscard]] b8 validateIndirectBuffer(Buffer* buffer, u64 offsetBytes, u64 commandSizeBytes, u32 commandCount, TStringView commandName);
    [[nodiscard]] Expected<NotNull<Buffer*>> prepareDrawIndirect(u32 offsetBytes, u32 drawCount, u64 commandSizeBytes, TStringView operationLabel, TStringView commandName, VulkanDetail::IndirectDrawIndexMode::Enum indexMode);
    void clearColorTexture(Texture& texture, TextureSubresourceSet subresources, const VkClearColorValue& clearValue, b8 integerValue, b8 signedIntegerValue);
    void clearColorTextureBox(Texture& texture, TextureSubresourceSet subresources, const Box& box, const VkClearColorValue& clearValue, b8 integerValue, b8 signedIntegerValue);
    b8 clearActiveRenderPassColorTextureRect(Texture& texture, const TextureSubresourceSet& resolvedSubresources, const Rect& rect, const VkClearColorValue& clearValue);
    b8 clearActiveRenderPassDepthStencilTextureRect(Texture& texture, const TextureSubresourceSet& resolvedSubresources, const Rect& rect, b8 clearDepth, f32 depth, b8 clearStencil, u8 stencil);
    [[nodiscard]] b8 validateTextureTransferResources(Texture& dest, Texture& src, ResourceStates::Mask destState, ResourceStates::Mask srcState, TStringView operationName);
    [[nodiscard]] b8 validateStagingTextureCopyResources(StagingTexture& stagingTexture, Texture& texture, CpuAccessMode::Enum requiredCpuAccess, VkImageUsageFlags requiredImageUsage, TStringView operationName);
    [[nodiscard]] b8 validateStagingTextureCopyQueueCapability(const TextureDesc& desc, const VkBufferImageCopy& region, b8 depthStencilCopy, TStringView operationName);
    Expected<VkBufferImageCopy> prepareStagingTextureCopy(StagingTexture& stagingResource, Texture& textureResource, const TextureSlice& stagingSlice, const TextureSlice& textureSlice)const noexcept;
    [[nodiscard]] Expected<BufferSuballocation> prepareUploadStaging(usize dataSize, TStringView operationName, u32 alignment = s_DefaultUploadSuballocationAlignment);
    [[nodiscard]] Expected<BufferSuballocation> prepareUploadStaging(const void* data, usize dataSize, TStringView operationName, u32 alignment = s_DefaultUploadSuballocationAlignment);
    [[nodiscard]] b8 validateWriteBufferDestination(u64 destOffsetBytes, u64 dataSize, Buffer& buffer, ResourceStates::Mask& outPermanentState);
    [[nodiscard]] b8 retainGraphUploadStagingLease(UploadStagingLease& lease);
    [[nodiscard]] Expected<VulkanDetail::TextureUploadPlan> prepareTextureUpload(
        Texture& dest,
        u32 arraySlice,
        u32 mipLevel,
        usize rowPitch,
        usize depthPitch,
        TextureUploadAspect::Enum aspect,
        TStringView operationName
    );
    [[nodiscard]] b8 canUseTextureUploadSlice(const GpuUploadStagingSlice& slice, const VulkanDetail::TextureUploadPlan& plan)const noexcept;
    [[nodiscard]] b8 recordBufferImageUploadCopy(Texture& dest, Buffer& stagingBuffer, u64 stagingOffset, VkBufferImageCopy region);
    [[nodiscard]] Expected<VkDeviceAddress> suballocateBuildScratchAddress(u64 buildScratchSize, u64 scratchAlignment, TStringView operationName);
    [[nodiscard]] Expected<BufferSuballocation> suballocateBuildInput(u64 byteCount, u64 deviceAddressAlignment, TStringView operationName);
    [[nodiscard]] b8 validateTopLevelAccelStructBuildPrefix(
        const void* instanceSource,
        TStringView nullSourceReason,
        usize numInstances,
        RayTracingAccelStructBuildFlags::Mask buildFlags,
        TStringView capabilityOperation,
        TStringView operationName,
        RayTracingAccelStruct* accelStructResource,
        VkBuildAccelerationStructureFlagsKHR& outVkBuildFlags
    );
    [[nodiscard]] b8 validateTopLevelAccelStructReferences(const TlasBuildReferences& buildReferences, RayTracingAccelStructBuildFlags::Mask buildFlags);
    [[nodiscard]] Expected<b8> validateAccelStructBuildSignature(
        AccelStruct& accelStruct,
        VkAccelerationStructureTypeKHR accelStructType,
        VkBuildAccelerationStructureFlagsKHR buildFlags,
        const AccelStructGeometryBuildSignature* geometrySignatures,
        usize geometrySignatureCount,
        b8 performUpdate,
        TStringView operationName
    );
    b8 buildTopLevelAccelStructFromInstanceData(
        RayTracingAccelStruct& as,
        VkDeviceAddress instanceDataAddress,
        usize numInstances,
        RayTracingAccelStructBuildFlags::Mask buildFlags,
        VkBuildAccelerationStructureFlagsKHR vkBuildFlags,
        TStringView operationName,
        const TlasBuildReferences& buildReferences
    );
    [[nodiscard]] b8 hasActiveGpuCrashMarkers()const noexcept;
    [[nodiscard]] CommandMarkerRecordingToken beginMarkerLease(const AStringView name);
    [[nodiscard]] b8 endMarkerLease(const CommandMarkerRecordingToken& token);
    void abandonMarkerLease(const CommandMarkerRecordingToken& token)noexcept;
    [[nodiscard]] b8 markerLeaseMatchesTop(const CommandMarkerRecordingToken& token)const noexcept;
    void closeTopMarkerWithoutCallbacks()noexcept;
    void resetMarkerState();
    void resetMarkerStateWithoutCallbacks()noexcept;
    void discardUnsubmittedUploadChunks();
    void abandonUnsubmittedUploadChunks()noexcept;


private:
    struct ResolvedVertexBinding{
        const BufferDesc* bufferDesc = nullptr;
        u64 offset = 0u;
        u32 stride = 0u;
        u32 requiredElementBytes = 0u;
        u32 stateVertexIndex = 0u;
        b8 instanceRate = false;
    };

    struct CachedDynamicGraphicsState{
        f32 depthBiasConstant = 0.f;
        f32 depthBiasClamp = 0.f;
        f32 depthBiasSlope = 0.f;
        Color blendConstantColor{};
        u8 stencilReadMask = 0u;
        u8 stencilWriteMask = 0u;
        u8 stencilRef = 0u;
        b8 staticDefaultsBound = false;
        b8 valid = false;
    };
    struct CachedDescriptorBufferOffsets{
        const GpuDescriptorHeap* heap = nullptr;
        VkPipelineLayout pipelineLayout = VK_NULL_HANDLE;
        u64 heapBindingVersion = 0u;
        u64 descriptorGeneration = 0u;
        VkDeviceSize resourceOffset = 0u;
        VkDeviceSize samplerOffset = 0u;
        VkDeviceSize accelStructOffset = 0u;
        b8 hasAccelStruct = false;
        b8 valid = false;
    };

    static constexpr usize s_MaxPendingBufferCopies = 64u;
    static constexpr u8 s_DirtyGraphicsState = 1u << 0u;
    static constexpr u8 s_DirtyComputeState = 1u << 1u;
    static constexpr u8 s_DirtyMeshletState = 1u << 2u;
    static constexpr u8 s_DirtyRayTracingState = 1u << 3u;


private:
    const CommandListParameters m_creationDesc;
    CommandListParameters m_desc;
    GpuPhysicalQueueInfo m_cachedPhysicalQueueInfo{};
    Queue* m_cachedQueue = nullptr;
    TrackedCommandBufferPtr m_currentCmdBuf;
    StateTracker m_stateTracker;
    VulkanDetail::HostReadbackBarrierTracker m_hostReadbackBarrierTracker;
    u64 m_recordingLeaseSerial = 0u;
    u64 m_submissionScopeIdentity = 0u;
    Atomic<u64> m_graphRecordingOwnershipSerial{ 0u };
    mutable Atomic<u8> m_graphPublicationState{ s_GraphPublicationUnowned };
    b8 m_isRecording = false;
    b8 m_commandRecordingFailed = false;
    b8 m_renderPassActive = false;
    b8 m_descriptorBuffersBound = false;
    b8 m_hasCachedPhysicalQueueInfo = false;
    b8 m_cachedQueueContractValid = false;
    b8 m_universalGraphicsCompute = false;
    b8 m_taskComputeOnlyBarriers = false;
    b8 m_hasBoundGraphicsState = false;
    b8 m_graphicsBuffersValidatedInPass = false;
    b8 m_hasBoundComputeState = false;
    b8 m_hasBoundMeshletState = false;
    b8 m_graphicsDrawStateValid = false;
    b8 m_graphicsDrawIndexedValid = false;
    b8 m_graphicsHasInstanceVertexBindings = false;
    b8 m_hasPendingBufferCopies = false;
    u8 m_recordingFastCapabilityMask = 0u;
    u8 m_dirtyPipelineStateMask = 0u;
    GpuQueueCapability::Mask m_activePipelineRequiredCapability = GpuQueueCapability::None;
    u32 m_activePipelinePushConstantBytes = 0u;
    u32 m_barrierBatchDepth = 0u;
    VkPipelineLayout m_activePipelineLayout = VK_NULL_HANDLE;
    Array<CachedDescriptorBufferOffsets, 3u> m_boundDescriptorBufferOffsets{};
    u32 m_resolvedVertexBindingCount = 0u;
    Array<ResolvedVertexBinding, s_MaxVertexAttributes> m_resolvedVertexBindings{};
    u64 m_lastSubmitBatchStamp = 0u;
    u64 m_lastExecuteBatchStamp = 0u;
    u64 m_nativeRecordingID = 0u;
    u64 m_nextMarkerSerial = 0u;
    u64 m_pendingCopyMaxDstEnd = 0u;
    GraphicsVector<MarkerStackEntry> m_markerStack;
    Framebuffer* m_renderPassFramebuffer = nullptr;
#if defined(NWB_DEBUG)
    GpuQueueCapability::Mask m_taskCapabilitiesUsed = GpuQueueCapability::None;
    GpuQueueCapability::Mask m_taskDeclaredCapabilities = GpuQueueCapability::None;
    b8 m_taskCapabilityTracking = false;
#endif

    GraphicsState m_currentGraphicsState;
    ComputeState m_currentComputeState;
    MeshletState m_currentMeshletState;
    RayTracingState m_currentRayTracingState;
    CachedDynamicGraphicsState m_cachedDynamicGraphicsState{};
    Buffer* m_lastValidatedWriteBuffer = nullptr;
    ResourceStates::Mask m_lastValidatedWriteBufferPermanentState = ResourceStates::Unknown;
    UploadStagingLease* m_lastRetainedUploadLease = nullptr;

    Device& m_device;
    const VulkanContext& m_context;
    GpuCrashMarkerTracker m_gpuCrashMarkerTracker;

    VkBuffer m_pendingCopySrc = VK_NULL_HANDLE;
    VkBuffer m_pendingCopyDst = VK_NULL_HANDLE;
    u32 m_pendingBufferCopyCount = 0u;
    u32 m_pendingCopyBarrierCount = 0u;
    Array<VkBufferCopy, s_MaxPendingBufferCopies> m_pendingBufferCopies{};
    Array<VkBufferMemoryBarrier2, s_MaxPendingBufferCopies> m_pendingCopyBarriers{};
    Vector<VkImageMemoryBarrier2, Alloc::GlobalArena> m_pendingImageBarriers;
    Vector<VkBufferMemoryBarrier2, Alloc::GlobalArena> m_pendingBufferBarriers;
    HashMap<TextureSubresourceStateKey, GpuPhysicalQueueId, Alloc::GlobalArena, TextureSubresourceStateKeyHasher, TextureSubresourceStateKeyEqualTo> m_textureOwnershipReleaseDestinations;
    HashMap<NotNull<Buffer*>, Vector<BufferOwnershipRelease, Alloc::GlobalArena>, Alloc::GlobalArena, Hasher<NotNull<Buffer*>>, EqualTo<NotNull<Buffer*>>> m_bufferOwnershipReleaseDestinations;
};

template<typename PipelineT>
inline void CommandList::applyRasterPipelineAndDynamicState(
    PipelineT* const pipelinePtr,
    const b8 pipelineChanged,
    const Color& blendConstantColor,
    const b8 blendConstantsChanged,
    const u8 dynamicStencilRefValue,
    const b8 dynamicStencilRefChanged,
    const b8 updateDynamicStateOnUnchanged
)noexcept{
    if(!pipelinePtr){
        updateActivePushConstantPipeline(VK_NULL_HANDLE, 0u, GpuQueueCapability::None);
        return;
    }

    auto& pipeline = *MakeNotNull(pipelinePtr);
    updateActivePushConstantPipeline(pipeline.pipelineLayout, pipeline.pushConstantByteSize, GpuQueueCapability::Graphics);
    if(pipelineChanged){
        retainResource(&pipeline);
        m_context.deviceDispatch.vkCmdBindPipeline(m_currentCmdBuf->m_cmdBuf, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline.m_pipeline);
        setRasterDynamicState(pipeline.m_desc.renderState, blendConstantColor, dynamicStencilRefValue);
        return;
    }

    if(updateDynamicStateOnUnchanged){
        if(blendConstantsChanged)
            setGraphicsBlendConstantsIfChanged(blendConstantColor);
        if(pipeline.m_desc.renderState.depthStencilState.dynamicStencilRef && dynamicStencilRefChanged)
            setGraphicsStencilReferenceIfChanged(dynamicStencilRefValue);
    }
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

